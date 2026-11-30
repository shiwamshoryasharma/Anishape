import type {ViewProps} from 'react-native';
import codegenNativeComponent from 'react-native/Libraries/Utilities/codegenNativeComponent';

// Native D3D12 viewport (Fabric component implemented in native/bridge/ViewportComponent.cpp).
// The viewport id is passed through the standard `testID` prop.
export interface NativeProps extends ViewProps {}

export default codegenNativeComponent<NativeProps>('AnishapeViewport');
