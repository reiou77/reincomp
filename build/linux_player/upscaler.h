#pragma once

// Fsr31.so is loaded only on a GPU launch with an upscaler selected. Keep
// Vulkan, NGX and the shader library out of GameAssembly's dependencies.
struct LinuxUpscaler {
    void (*beforeCull)(void *);
    const void *(*texture)(void *, int, const void *);
    const void *(*blit)(void *, const void *);
    void *(*draw)(void *, void *);
    void (*execute)(void *);
};
using BindUpscaler = const LinuxUpscaler *(*)(void *assembly);
