// Idempotent fixes so React Native Windows builds with "Build Tools only" (no UWP workload).
// Run automatically by scripts/build-windows.ps1.
import fs from 'node:fs';
import path from 'node:path';

const rnw = path.resolve('node_modules/react-native-windows');
const props = path.join(rnw, 'PropertySheets/React.Cpp.props');
const marker = '<PrecompiledHeaderFile>pch.h</PrecompiledHeaderFile>';
let s = fs.readFileSync(props, 'utf8');
if (!s.includes(marker)) {
  s = s.replace('</Project>', `  <ItemDefinitionGroup><ClCompile>${marker}</ClCompile></ItemDefinitionGroup>\n</Project>`);
  fs.writeFileSync(props, s);
  console.log('patched', props);
} else {
  console.log('already patched');
}
