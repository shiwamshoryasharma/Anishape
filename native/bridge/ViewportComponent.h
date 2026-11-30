// RNW bridge for the native D3D12 viewport (M1): Fabric component "AnishapeViewport" + native module "AnishapeEngine".
#pragma once
#include "pch.h"

namespace anishape::bridge {
/// Registers the AnishapeViewport Fabric component. The AnishapeEngine native module registers itself via REACT_MODULE.
void RegisterViewportComponent(winrt::Microsoft::ReactNative::IReactPackageBuilder const& packageBuilder) noexcept;
}  // namespace anishape::bridge
