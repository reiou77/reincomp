#define _GNU_SOURCE
#include "elfload.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include "elf64.h"
#else
#include <elf.h>
#include <sys/mman.h>
#endif

#ifndef R_AARCH64_ABS64
#define R_AARCH64_ABS64 257
#define R_AARCH64_GLOB_DAT 1025
#define R_AARCH64_JUMP_SLOT 1026
#define R_AARCH64_RELATIVE 1027
#endif

static uint8_t *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = malloc(size);
    if (data && fread(data, 1, size, f) != (size_t)size) data = (free(data), NULL);
    fclose(f);
    return data;
}

static int relocate(struct elf_image *image, const Elf64_Rela *rela, size_t count, elf_resolver resolve, int bias_absolute_symbols) {
    const Elf64_Sym *syms = image->dynsym;
    for (size_t i = 0; i < count; i++) {
        uint64_t *slot = (uint64_t *)(image->base + rela[i].r_offset);
        uint32_t type = ELF64_R_TYPE(rela[i].r_info), sym = ELF64_R_SYM(rela[i].r_info);
        if (type == R_AARCH64_RELATIVE) {
            *slot = (uint64_t)image->base + rela[i].r_addend;
        } else if (type == R_AARCH64_GLOB_DAT || type == R_AARCH64_JUMP_SLOT || type == R_AARCH64_ABS64) {
            const char *name = image->dynstr + syms[sym].st_name;
            void *target = syms[sym].st_shndx == SHN_ABS && !bias_absolute_symbols ? (void *)(uintptr_t)syms[sym].st_value :
                syms[sym].st_shndx != SHN_UNDEF ? image->base + syms[sym].st_value : resolve(name);
            if (!target && syms[sym].st_shndx == SHN_UNDEF && ELF64_ST_BIND(syms[sym].st_info) != STB_WEAK) {
                fprintf(stderr, "elfload: unresolved import %s\n", name);
                return -1;
            }
            *slot = (uint64_t)target + rela[i].r_addend;
        } else {
            fprintf(stderr, "elfload: unsupported relocation type %u\n", type);
            return -1;
        }
    }
    return 0;
}

static int elf_load_impl(const char *path, uintptr_t base, elf_resolver resolve, struct elf_image *image, int bias_absolute_symbols, size_t reserved_span) {
    memset(image, 0, sizeof *image);
    const uint8_t *file = read_file(path);
    if (!file) return perror(path), -1;
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)file;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) || eh->e_machine != EM_AARCH64) {
        fprintf(stderr, "elfload: %s is not an AArch64 ELF\n", path);
        free((void *)file);
        return -1;
    }
    const Elf64_Phdr *ph = (const Elf64_Phdr *)(file + eh->e_phoff);
    size_t span = 0;
    for (int i = 0; i < eh->e_phnum; i++)
        if (ph[i].p_type == PT_LOAD && ph[i].p_vaddr + ph[i].p_memsz > span) span = ph[i].p_vaddr + ph[i].p_memsz;
    span = (span + 0xffff) & ~(size_t)0xffff;
    void *map;
#ifdef _WIN32
    // The ARM64 image is data only. Executable x86 code is linked separately.
    if (reserved_span && span != reserved_span) {
        fprintf(stderr, "elfload: reserved range does not match ELF image span\n");
        free((void *)file);
        return -1;
    }
    map = VirtualAlloc((void *)base, span, reserved_span ? MEM_COMMIT : MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (map != (void *)base) {
        fprintf(stderr, "elfload: VirtualAlloc at %#llx failed (%lu)\n", (unsigned long long)base, GetLastError());
        if (map) VirtualFree(map, 0, MEM_RELEASE);
        free((void *)file);
        return -1;
    }
#else
    int protection = PROT_READ | PROT_WRITE;
#if defined(__aarch64__)
    // The native ARM comparison runs the original instructions in this mapping.
    protection |= PROT_EXEC;
#endif
    map = mmap((void *)base, span, protection,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (map != (void *)base) {
        if (map == MAP_FAILED) perror("elfload: mmap");
        else {
            fprintf(stderr, "elfload: requested guest address is unavailable\n");
            munmap(map, span);
        }
        free((void *)file);
        return -1;
    }
#endif
    image->base = map, image->span = span, image->file = file;

    const Elf64_Dyn *dyn = NULL;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == PT_LOAD) memcpy(image->base + ph[i].p_vaddr, file + ph[i].p_offset, ph[i].p_filesz);
        if (ph[i].p_type == PT_DYNAMIC) dyn = (const Elf64_Dyn *)(image->base + ph[i].p_vaddr);
    }
    // The symbol count comes from the section headers, which these libraries keep.
    const Elf64_Shdr *sh = (const Elf64_Shdr *)(file + eh->e_shoff);
    for (int i = 0; i < eh->e_shnum; i++)
        if (sh[i].sh_type == SHT_DYNSYM) image->nsyms = sh[i].sh_size / sizeof(Elf64_Sym);

    const Elf64_Rela *rela = NULL, *jmprel = NULL;
    size_t relasz = 0, pltrelsz = 0;
    for (; dyn && dyn->d_tag != DT_NULL; dyn++) {
        uint8_t *at = image->base + dyn->d_un.d_ptr;
        switch (dyn->d_tag) {
        case DT_SYMTAB: image->dynsym = at; break;
        case DT_STRTAB: image->dynstr = (const char *)at; break;
        case DT_RELA: rela = (const Elf64_Rela *)at; break;
        case DT_RELASZ: relasz = dyn->d_un.d_val; break;
        case DT_JMPREL: jmprel = (const Elf64_Rela *)at; break;
        case DT_PLTRELSZ: pltrelsz = dyn->d_un.d_val; break;
        }
    }
    if (relocate(image, rela, relasz / sizeof(Elf64_Rela), resolve, bias_absolute_symbols) ||
        relocate(image, jmprel, pltrelsz / sizeof(Elf64_Rela), resolve, bias_absolute_symbols))
        return -1;
#ifndef _WIN32
    __builtin___clear_cache((char *)image->base, (char *)image->base + span);
#endif
    return 0;
}

int elf_load(const char *path, uintptr_t base, elf_resolver resolve, struct elf_image *image) {
    return elf_load_impl(path, base, resolve, image, 0, 0);
}

int elf_load_bionic(const char *path, uintptr_t base, elf_resolver resolve, struct elf_image *image) {
    return elf_load_impl(path, base, resolve, image, 1, 0);
}
#ifdef _WIN32
int elf_load_bionic_reserved(const char *path, void *reservation, size_t span, elf_resolver resolve, struct elf_image *image) {
    return elf_load_impl(path, (uintptr_t)reservation, resolve, image, 1, span);
}
#endif

void elf_release_file(struct elf_image *image) {
    free((void *)image->file);
    image->file = NULL;
}

void *elf_symbol(const struct elf_image *image, const char *name) {
    const Elf64_Sym *syms = image->dynsym;
    for (size_t i = 0; i < image->nsyms; i++)
        if (syms[i].st_shndx != SHN_UNDEF && !strcmp(image->dynstr + syms[i].st_name, name))
            return syms[i].st_shndx == SHN_ABS ? (void *)(uintptr_t)syms[i].st_value : image->base + syms[i].st_value;
    return NULL;
}
