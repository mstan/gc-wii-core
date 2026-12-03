/* SPDX-License-Identifier: MIT */
#pragma once
#if defined(__MINGW32__) && defined(WEBGPU_DAWN)
#include <dawn/native/DawnNative.h>
namespace gc_wii::dawn_mingw {
wgpu::Instance create_instance(const wgpu::InstanceDescriptor&,
                              const dawn::native::DawnInstanceDescriptor&);
}
#endif
