/* SPDX-License-Identifier: MIT */
#if defined(__MINGW32__) && defined(WEBGPU_DAWN)
#include <dawn/native/DawnNative.h>

/* This public chain record contains only C ABI fields. Its member defaults
 * initialize every payload field; set the tag locally so MinGW never calls
 * the Microsoft-mangled constructor from the pinned prebuilt library. All
 * actual graphics calls still use Dawn's exported WebGPU C interface. */
dawn::native::DawnInstanceDescriptor::DawnInstanceDescriptor() {
    nextInChain=nullptr;
    sType=wgpu::SType::DawnInstanceDescriptor;
}
#endif
