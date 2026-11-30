// Typed wrapper over the native "AnishapeEngine" module (C++/WinRT, native/bridge/ViewportComponent.cpp).
import {DeviceEventEmitter, NativeModules} from 'react-native';

type Raw = {
  getAdapters(): Promise<string>;
  telemetry(viewportId: string): Promise<string>;
  command(viewportId: string, json: string): Promise<string>;
};
const raw = NativeModules.AnishapeEngine as Raw | undefined;

export type AdapterInfo = {
  name: string; vendorId: number; deviceId: number; luid: string; dedicatedVramMB: number; sharedMemMB: number;
  driver: string; software: boolean; d3d12: boolean; resourceBindingTier: number; maxShaderModel: string; selected: boolean;
};
export type ViewportTelemetry = {
  adapter: string; width: number; height: number; fps: number; cpuFrameMs: number; gpuFrameMs: number;
  vramUsedMB: number; vramBudgetMB: number; frames: number; deviceRecreations: number; selected: number; ortho: boolean; error?: string;
};
export type ViewportEvent =
  | {type: 'ready'; adapter: string}
  | {type: 'selection'; viewportId: string; id: number}
  | {type: 'deviceRecreated'}
  | {type: 'error'; message: string};

type Test = {testMinimizeRestore(): Promise<string>; launchArgs(): Promise<string>; writeReport(json: string): Promise<string>; quit(): void};
const testApi = NativeModules.AnishapeEngine as Test | undefined;
export const launchArgs = async (): Promise<string> => (testApi ? testApi.launchArgs() : '');
export const writeReport = (json: string) => testApi?.writeReport(json);
export const testMinimizeRestore = async (): Promise<string> => (testApi ? testApi.testMinimizeRestore() : "unavailable");
export const quitApp = () => testApi?.quit();

export const nativeAvailable = !!raw;
export const getAdapters = async (): Promise<AdapterInfo[]> => (raw ? JSON.parse(await raw.getAdapters()) : []);
export const getTelemetry = async (id: string): Promise<ViewportTelemetry | null> => {
  if (!raw) { return null; }
  const t = JSON.parse(await raw.telemetry(id));
  return t.adapter || t.error ? t : null;
};
export const command = (id: string, cmd: object) => raw?.command(id, JSON.stringify(cmd));
export const onViewportEvent = (cb: (e: ViewportEvent) => void) => {
  const sub = DeviceEventEmitter.addListener('anishapeViewport', (s: string) => {
    try { cb(JSON.parse(s)); } catch {}
  });
  return () => sub.remove();
};
