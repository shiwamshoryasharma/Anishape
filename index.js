/**
 * @format
 */

import { AppRegistry } from 'react-native';
import App from './App';
import ViewportLab from './src/ViewportLab';
import { name as appName } from './app.json';

AppRegistry.registerComponent(appName, () => App);
// M1 gate screen: native D3D12 viewport hosted as a Fabric component (launch with --viewport-lab).
AppRegistry.registerComponent('AnishapeViewportLab', () => ViewportLab);
