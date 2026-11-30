// AnishapeStudio.cpp : Defines the entry point for the application.
//

#include "pch.h"
#include "AnishapeStudio.h"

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

static int RunApp(HINSTANCE instance) {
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
  appWindow.Resize({1500, 880}); // physical px: fits a 1080p screen at up to 125% scaling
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
  const bool lab = wcsstr(GetCommandLineW(), L"--viewport-lab") != nullptr;
  if (!lab) StartEngine(appDirectory);

  // Get the ReactViewOptions so we can set the initial RN component to load
  auto viewOptions{reactNativeWin32App.ReactViewOptions()};
  viewOptions.ComponentName(lab ? L"AnishapeViewportLab" : L"AnishapeStudio");

  // Start the app
  reactNativeWin32App.Start();
  return 0;
}
