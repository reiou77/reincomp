// The loader can release its input once the host has copied the ELF metadata.
// A symbol lookup must still use the relocated image, including its strings.
#define _GNU_SOURCE
#include "../../runtime/elfload.h"
#include "../../runtime/elf64.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

struct fixture {
    Elf64_Ehdr header;
    Elf64_Phdr segments[2];
    Elf64_Dyn dynamic[3];
    Elf64_Shdr section;
    Elf64_Sym symbol;
    char name[8];
    int value;
};

int main(void) {
    struct fixture f = {0};
    memcpy(f.header.e_ident, ELFMAG, SELFMAG);
    f.header.e_machine = EM_AARCH64;
    f.header.e_phoff = offsetof(struct fixture, segments);
    f.header.e_phnum = 2;
    f.header.e_shoff = offsetof(struct fixture, section);
    f.header.e_shnum = 1;
    f.segments[0].p_type = PT_LOAD;
    f.segments[0].p_filesz = f.segments[0].p_memsz = sizeof(f);
    f.segments[1].p_type = PT_DYNAMIC;
    f.segments[1].p_vaddr = offsetof(struct fixture, dynamic);
    f.dynamic[0].d_tag = DT_SYMTAB;
    f.dynamic[0].d_un.d_ptr = offsetof(struct fixture, symbol);
    f.dynamic[1].d_tag = DT_STRTAB;
    f.dynamic[1].d_un.d_ptr = offsetof(struct fixture, name);
    f.section.sh_type = SHT_DYNSYM;
    f.section.sh_size = sizeof(f.symbol);
    f.symbol.st_shndx = 1;
    f.symbol.st_value = offsetof(struct fixture, value);
    strcpy(f.name, "sample");
    f.value = 42;
    const char *path = "sample.elf";
    FILE *file = fopen(path, "wb");
    assert(file && fwrite(&f, sizeof(f), 1, file) == 1 && !fclose(file));

    struct elf_image image;
    const size_t span = 65536;
#ifdef _WIN32
    void *base = VirtualAlloc(NULL, span, MEM_RESERVE, PAGE_NOACCESS);
    assert(base && !elf_load_bionic_reserved(path, base, span, NULL, &image));
#else
    void *base = mmap(NULL, span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(base != MAP_FAILED && !munmap(base, span));
    assert(!elf_load_bionic(path, (uintptr_t)base, NULL, &image));
#endif
    assert(image.file && image.file != image.base && image.base == base);
    assert(image.nsyms == 1 && image.span == span);
    assert(image.dynsym == image.base + offsetof(struct fixture, symbol));
    assert(image.dynstr == (char *)image.base + offsetof(struct fixture, name));
    elf_release_file(&image);
    assert(!image.file);
    elf_release_file(&image);
    assert(*(int *)elf_symbol(&image, "sample") == f.value);
    assert(!elf_symbol(&image, "unknown"));
#ifdef _WIN32
    assert(VirtualFree(base, 0, MEM_RELEASE));
#else
    assert(!munmap(base, span));
#endif
    assert(!remove(path));
}
