/* SPDX-License-Identifier: MIT */
#if defined(__MINGW32__) && defined(WEBGPU_DAWN)
#include "dawn_mingw.hpp"
#include <cstddef>
#include <stdexcept>
#include <type_traits>

/* Supply the local C++ constructor, then marshal the native extension at the
 * actual C call below. GCC may reuse ChainedStruct's tail padding for the
 * first derived member; Microsoft's library does not. */
dawn::native::DawnInstanceDescriptor::DawnInstanceDescriptor() {
    nextInChain=nullptr;
    sType=wgpu::SType::DawnInstanceDescriptor;
}

wgpu::Instance gc_wii::dawn_mingw::create_instance(
        const wgpu::InstanceDescriptor& descriptor,
        const dawn::native::DawnInstanceDescriptor& native) {
    // A contained C chain reserves its entire size, including tail padding.
    // These are the public native descriptor fields in the pinned Dawn API.
    struct NativeDescriptor {
        WGPUChainedStruct chain;
        uint32_t additionalRuntimeSearchPathsCount;
        const char* const* additionalRuntimeSearchPaths;
        dawn::platform::Platform* platform;
        dawn::native::BackendValidationLevel backendValidationLevel;
        bool beginCaptureOnStartup;
        WGPULoggingCallbackInfo loggingCallbackInfo;
    };
    static_assert(std::is_standard_layout_v<NativeDescriptor>);
    static_assert(offsetof(NativeDescriptor, additionalRuntimeSearchPathsCount) == sizeof(WGPUChainedStruct));
    // A host C++ virtual interface cannot cross this compiler ABI boundary.
    if (native.platform)
        throw std::runtime_error("The MinGW Dawn adapter cannot use a custom C++ platform.");
    NativeDescriptor wire{
        {const_cast<WGPUChainedStruct*>(reinterpret_cast<const WGPUChainedStruct*>(native.nextInChain)),
         static_cast<WGPUSType>(native.sType)},
        native.additionalRuntimeSearchPathsCount,
        native.additionalRuntimeSearchPaths,
        nullptr,
        native.backendValidationLevel,
        native.beginCaptureOnStartup,
        native.loggingCallbackInfo,
    };
    auto copy = descriptor;
    copy.nextInChain = reinterpret_cast<const wgpu::ChainedStruct*>(&wire.chain);
    return wgpu::CreateInstance(&copy);
}
#endif
