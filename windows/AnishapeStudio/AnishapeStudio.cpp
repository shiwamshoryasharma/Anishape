// AnishapeStudio.cpp : Defines the entry point for the application.
//

#include "pch.h"
#include "AnishapeStudio.h"
#include <algorithm>

#include "AutolinkedNativeModules.g.h"

#include "NativeModules.h"
#include "ViewportComponent.h"

// A PackageProvider containing any turbo modules you define within this app project
struct CompReactPackageProvider
    : winrt::implements<CompReactPackageProvider, winrt::Microsoft::ReactNative::IReactPackageProvider> {
 public: // IReactPackageProvider
  void CreatePackage(winrt::Microsoft::ReactNative::IReactPackageBuilder const &packageBuilder) noexcept {
    AddAttributedModules(packageBuilder, true);
    anishape::bridge::RegisterViewportComponent(packageBuilder);
  }
};

// Starts the native GPU engine (viewport + scene server) and ties its lifetime to this process.
static void StartEngine(const wchar_t *appDirectory) {
  static HANDLE job = CreateJobObjectW(nullptr, nullptr); // intentionally never closed: killed with the app
  if (job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
  }
  std::wstring exe = std::wstring(appDirectory) + L"\\engine\\anishape-engine.exe";
  std::wstring cmd = L"\"" + exe + L"\" --parent-pid " + std::to_wstring(GetCurrentProcessId());
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, appDirectory, &si, &pi)) {
    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
}

// The entry point of the Win32 application
// Unpackaged app: attach to the installed Windows App Runtime 1.8 (framework package) before any WinUI/WinAppSDK type is used.
static void InitWindowsAppRuntime() {
  using Fn = HRESULT(STDAPICALLTYPE *)(UINT32, PCWSTR, UINT64);
  HMODULE m = LoadLibraryW(L"Microsoft.WindowsAppRuntime.Bootstrap.dll");
  auto init = m ? reinterpret_cast<Fn>(GetProcAddress(m, "MddBootstrapInitialize")) : nullptr;
  if (!init) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND));
  winrt::check_hresult(init(0x00010008, L"", 0)); // 1.8, any servicing version
}

static int RunApp(HINSTANCE instance);
_Use_decl_annotations_ int CALLBACK WinMain(HINSTANCE instance, HINSTANCE, PSTR /* commandLine */, int showCmd) {
  try {
    return RunApp(instance);
  } catch (winrt::hresult_error const &e) {
    std::wstring msg = L"Anishape failed to start (0x" + std::to_wstring(static_cast<uint32_t>(e.code())) + L"): " + e.message().c_str() + L" Install the Windows App Runtime 1.8 (x64) from https://aka.ms/windowsappsdk and try again.";
    wchar_t path[MAX_PATH];
    GetTempPathW(MAX_PATH, path);
    std::wstring log = std::wstring(path) + L"anishape-host.log";
    HANDLE h = CreateFileW(log.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) { DWORD n; WriteFile(h, msg.c_str(), (DWORD)(msg.size() * 2), &n, nullptr); CloseHandle(h); }
    MessageBoxW(nullptr, msg.c_str(), L"Anishape", MB_ICONERROR);
    return 1;
  }
}

// Local crash diagnostics: writes the exception, faulting module+RVA and a symbolised stack (when PDBs are found via
// ANISHAPE_SYMBOLS or next to the exe) to %TEMP%\anishape-crash.log. Nothing is sent anywhere.
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep) {
  wchar_t tmp[MAX_PATH];
  GetTempPathW(MAX_PATH, tmp);
  std::wstring path = std::wstring(tmp) + L"anishape-crash.log";
  FILE *f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"a") != 0 || !f) return EXCEPTION_CONTINUE_SEARCH;
  fprintf(f, "exception 0x%08lX at %p\n", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
  HANDLE proc = GetCurrentProcess();
  wchar_t sym[MAX_PATH] = L"";
  if (GetEnvironmentVariableW(L"ANISHAPE_SYMBOLS", sym, MAX_PATH) == 0) { GetModuleFileNameW(nullptr, sym, MAX_PATH); PathCchRemoveFileSpec(sym, MAX_PATH); }
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
  SymInitializeW(proc, sym, TRUE);
  void *frames[48];
  USHORT n = CaptureStackBackTrace(0, 48, frames, nullptr);
  alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
  for (USHORT i = 0; i < n; ++i) {
    DWORD64 addr = reinterpret_cast<DWORD64>(frames[i]), disp = 0;
    auto *si = reinterpret_cast<SYMBOL_INFO *>(buf);
    si->SizeOfStruct = sizeof(SYMBOL_INFO);
    si->MaxNameLen = 255;
    HMODULE mod = nullptr;
    wchar_t modName[MAX_PATH] = L"?";
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(frames[i]), &mod);
    if (mod) GetModuleFileNameW(mod, modName, MAX_PATH);
    const wchar_t *base = wcsrchr(modName, L'\\');
    if (SymFromAddr(proc, addr, &disp, si)) fprintf(f, "  #%u %ls+0x%llX  %s+0x%llX\n", i, base ? base + 1 : modName, addr - reinterpret_cast<DWORD64>(mod), si->Name, disp);
    else fprintf(f, "  #%u %ls+0x%llX\n", i, base ? base + 1 : modName, addr - reinterpret_cast<DWORD64>(mod));
  }
  fclose(f);
  return EXCEPTION_CONTINUE_SEARCH;
}

static int RunApp(HINSTANCE instance) {
  SetUnhandledExceptionFilter(CrashFilter);
  InitWindowsAppRuntime();
  // Initialize WinRT
  winrt::init_apartment(winrt::apartment_type::single_threaded);

  // Enable per monitor DPI scaling
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  // Find the path hosting the app exe file
  WCHAR appDirectory[MAX_PATH];
  GetModuleFileNameW(NULL, appDirectory, MAX_PATH);
  PathCchRemoveFileSpec(appDirectory, MAX_PATH);

  // Create a ReactNativeWin32App with the ReactNativeAppBuilder
  auto reactNativeWin32App{winrt::Microsoft::ReactNative::ReactNativeAppBuilder().Build()};

  // Configure the initial InstanceSettings for the app's ReactNativeHost
  auto settings{reactNativeWin32App.ReactNativeHost().InstanceSettings()};
  // Register any autolinked native modules
  RegisterAutolinkedNativeModulePackages(settings.PackageProviders());
  // Register any native modules defined within this app project
  settings.PackageProviders().Append(winrt::make<CompReactPackageProvider>());

#if BUNDLE
  // Load the JS bundle from a file (not Metro):
  // Set the path (on disk) where the .bundle file is located
  settings.BundleRootPath(std::wstring(L"file://").append(appDirectory).append(L"\\Bundle\\").c_str());
  // Set the name of the bundle file (without the .bundle extension)
  settings.JavaScriptBundleFile(L"index.windows");
  // Disable hot reload
  settings.UseFastRefresh(false);
#else
  // Load the JS bundle from Metro
  settings.JavaScriptBundleFile(L"index");
  // Enable hot reload
  settings.UseFastRefresh(true);
#endif
#if _DEBUG
  // For Debug builds
  // Enable Direct Debugging of JS
  settings.UseDirectDebugger(true);
  // Enable the Developer Menu
  settings.UseDeveloperSupport(true);
#else
  // For Release builds:
  // Disable Direct Debugging of JS
  settings.UseDirectDebugger(false);
  // Disable the Developer Menu
  settings.UseDeveloperSupport(false);
#endif

  // Get the AppWindow so we can configure its initial title and size
  auto appWindow{reactNativeWin32App.AppWindow()};
  appWindow.Title(L"Anishape");
  {  // physical px: up to 1500x880, never larger than the work area (taskbar excluded), centred so the status bar is always on screen
    using namespace winrt::Microsoft::UI::Windowing;
    const auto work = DisplayArea::GetFromWindowId(appWindow.Id(), DisplayAreaFallback::Nearest).WorkArea();
    const int32_t w = (std::min)(1500, work.Width - 24), h = (std::min)(880, work.Height - 24);
    appWindow.MoveAndResize({work.X + (work.Width - w) / 2, work.Y + (work.Height - h) / 2, w, h});
  }
  // Web-app look: no native title bar, our React UI draws it. System caption buttons stay (snap layouts, a11y).
  auto titleBar{appWindow.TitleBar()};
  titleBar.ExtendsContentIntoTitleBar(true);
  titleBar.PreferredHeightOption(winrt::Microsoft::UI::Windowing::TitleBarHeightOption::Tall);
  winrt::Windows::UI::Color clear{0, 0, 0, 0}, fg{255, 200, 210, 230}, hover{40, 120, 160, 255};
  titleBar.ButtonBackgroundColor(clear);
  titleBar.ButtonInactiveBackgroundColor(clear);
  titleBar.ButtonForegroundColor(fg);
  titleBar.ButtonHoverBackgroundColor(hover);
  titleBar.ButtonHoverForegroundColor(winrt::Windows::UI::Color{255, 255, 255, 255});
  const bool lab = wcsstr(GetCommandLineW(), L"--legacy") == nullptr;  // the native workbench is the default; --legacy starts the alpha-1 studio
  if (!lab) StartEngine(appDirectory);

  // Get the ReactViewOptions so we can set the initial RN component to load
  auto viewOptions{reactNativeWin32App.ReactViewOptions()};
  viewOptions.ComponentName(lab ? L"AnishapeViewportLab" : L"AnishapeStudio");

  // Start the app
  reactNativeWin32App.Start();
  return 0;
}
