#include "atl/apk_inspector.h"
#include "atl/windows_platform.h"
#include "atl/input_adapter.h"
#include "atl/win_media.h"
#include "atl/win_graphics.h"

#include <CommDlg.h>
#include <Windows.h>

#include <filesystem>
#include <iterator>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>

namespace {

constexpr wchar_t kWindowClass[] = L"ApkRunnerNativeWindow";
constexpr int kChooseButton = 1001;
constexpr int kInspectButton = 1002;
constexpr int kStageButton = 1003;
constexpr UINT kInspectComplete = WM_APP + 17;

struct InspectRequest {
  HWND window = nullptr;
  std::filesystem::path apk_path;
  bool stage = false;
};
struct InspectResult {
  bool success = false;
  std::wstring status;
  std::wstring details;
};

HWND g_status = nullptr;
HWND g_path = nullptr;
HWND g_details = nullptr;
std::filesystem::path g_selected_apk;
atl::win::NativeThread g_inspection_thread;
bool g_inspection_running = false;  // UI-thread-owned state.
atl::input::EventQueue g_android_input_events(8192);
std::unique_ptr<atl::win::D3D11Surface> g_graphics_surface;
std::unique_ptr<atl::win::AngleEglRuntime> g_angle_surface;

std::wstring widen_utf8(const std::string& text) {
  if (text.empty()) return {};
  const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                            static_cast<int>(text.size()), nullptr, 0);
  if (required <= 0) return L"[text conversion error]";
  std::wstring out(static_cast<std::size_t>(required), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                      out.data(), required);
  return out;
}

std::wstring build_summary_text(const atl::apk::ApkSummary& apk) {
  std::wstring out;
  auto append = [&](const std::string& value) { out += widen_utf8(value); };
  append("Package: " + apk.package_name + "\r\n");
  append("Application label: " + (apk.application_label.empty() ? std::string("not resolved (may be a resource reference)") : apk.application_label) + "\r\n");
  append("APK size: " + std::to_string(apk.apk_size) + " bytes\r\n");
  append("ZIP entries: " + std::to_string(apk.archive_entries) + "\r\n");
  append("DEX files: " + std::to_string(apk.dex_files.size()) + "\r\n");
  for (const auto& dex : apk.dex_files) append("  " + dex + "\r\n");
  append("Minimum SDK: " + (apk.min_sdk ? std::to_string(*apk.min_sdk) : std::string("unknown")) + "\r\n");
  append("Target SDK: " + (apk.target_sdk ? std::to_string(*apk.target_sdk) : std::string("unknown")) + "\r\n");
  append("Launcher activities: " + std::to_string(apk.launchable_activities.size()) + "\r\n");
  for (const auto& activity : apk.launchable_activities) append("  " + activity + "\r\n");
  append("Native libraries by ABI:\r\n");
  if (apk.native_libraries.empty()) append("  None\r\n");
  for (const auto& [abi, libraries] : apk.native_libraries) {
    append("  " + abi + " (" + std::to_string(libraries.size()) + ")\r\n");
    for (const auto& library : libraries) append("    " + library + "\r\n");
  }
  append("Permissions: " + std::to_string(apk.permissions.size()) + "\r\n");
  for (const auto& permission : apk.permissions) append("  " + permission + "\r\n");
  append("\r\nExecution status: NOT AVAILABLE. ART and Android framework are not integrated.\r\n");
  return out;
}

std::filesystem::path default_install_root() {
  const DWORD required = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
  if (required == 0) throw std::runtime_error("LOCALAPPDATA is not available for the current Windows user");
  std::wstring value(static_cast<std::size_t>(required), L'\0');
  const DWORD written = GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), required);
  if (written == 0 || written >= required) throw std::runtime_error("could not read LOCALAPPDATA");
  value.resize(written);
  return std::filesystem::path(value) / L"APKRunner" / L"apps";
}

unsigned __stdcall inspect_worker(void* raw_request) {
  std::unique_ptr<InspectRequest> request(static_cast<InspectRequest*>(raw_request));
  std::unique_ptr<InspectResult> result(new (std::nothrow) InspectResult{});
  if (!result) {
    (void)PostMessageW(request->window, kInspectComplete, 0, 0);
    return 1;
  }
  try {
    if (request->stage) {
      const auto staged = atl::apk::stage_apk(request->apk_path, default_install_root());
      result->success = true;
      result->status = L"APK staged in the current user's LocalAppData. It is not executable yet.";
      result->details = build_summary_text(staged.summary) +
          L"\r\nStaged APK: " + staged.apk_path.wstring() +
          L"\r\nPrivate data directory: " + staged.data_directory.wstring() +
          L"\r\n\r\nStaging is not Android PackageManager installation. ART and Android services are not integrated.\r\n";
    } else {
      const auto summary = atl::apk::inspect_apk(request->apk_path);
      result->success = true;
      result->status = L"APK structure validated. This does not mean the app can execute.";
      result->details = build_summary_text(summary);
    }
  } catch (const std::exception& error) {
    result->success = false;
    result->status = L"APK inspection failed. See details below.";
    result->details = widen_utf8(error.what());
  } catch (...) {
    result->success = false;
    result->status = L"APK inspection failed with an unknown error.";
    result->details = L"Unknown native exception while parsing APK.";
  }

  InspectResult* posted_result = result.release();
  if (!PostMessageW(request->window, kInspectComplete, 0, reinterpret_cast<LPARAM>(posted_result))) {
    delete posted_result;
  }
  return 0;
}

void choose_apk(HWND owner) {
  wchar_t filename[32768]{};
  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = owner;
  dialog.lpstrFilter = L"Android packages (*.apk)\0*.apk\0All files (*.*)\0*.*\0\0";
  dialog.lpstrFile = filename;
  dialog.nMaxFile = static_cast<DWORD>(std::size(filename));
  dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  dialog.lpstrDefExt = L"apk";
  if (GetOpenFileNameW(&dialog)) {
    g_selected_apk = std::filesystem::path(filename);
    SetWindowTextW(g_path, filename);
    SetWindowTextW(g_status, L"APK selected. Choose Inspect APK to validate its package contents.");
    SetWindowTextW(g_details, L"");
    EnableWindow(GetDlgItem(owner, kInspectButton), TRUE);
    EnableWindow(GetDlgItem(owner, kStageButton), TRUE);
  }
}

void start_operation(HWND window, bool stage) {
  if (g_selected_apk.empty() || g_inspection_running) return;
  SetWindowTextW(g_status, stage ? L"Validating and staging APK on a background Windows thread..." :
                                  L"Inspecting APK on a background Windows thread...");
  SetWindowTextW(g_details, L"");
  EnableWindow(GetDlgItem(window, kChooseButton), FALSE);
  EnableWindow(GetDlgItem(window, kInspectButton), FALSE);
  EnableWindow(GetDlgItem(window, kStageButton), FALSE);

  try {
    auto request = std::make_unique<InspectRequest>();
    request->window = window;
    request->apk_path = g_selected_apk;
    request->stage = stage;
    auto thread = atl::win::thread_start(inspect_worker, request.get());
    request.release();
    g_inspection_thread = std::move(thread);
    g_inspection_running = true;
  } catch (const std::exception& error) {
    EnableWindow(GetDlgItem(window, kChooseButton), TRUE);
    EnableWindow(GetDlgItem(window, kInspectButton), TRUE);
    EnableWindow(GetDlgItem(window, kStageButton), TRUE);
    SetWindowTextW(g_status, L"Could not start APK operation thread.");
    SetWindowTextW(g_details, widen_utf8(error.what()).c_str());
  }
}

void complete_inspection(HWND window, LPARAM payload) {
  std::unique_ptr<InspectResult> result(reinterpret_cast<InspectResult*>(payload));
  if (g_inspection_thread.handle != nullptr) {
    try { (void)atl::win::thread_join(g_inspection_thread); }
    catch (...) { /* The worker result remains authoritative for the inspection operation. */ }
    atl::win::thread_close(g_inspection_thread);
  }
  g_inspection_running = false;
  EnableWindow(GetDlgItem(window, kChooseButton), TRUE);
  EnableWindow(GetDlgItem(window, kInspectButton), !g_selected_apk.empty());
  EnableWindow(GetDlgItem(window, kStageButton), !g_selected_apk.empty());
  if (result) {
    SetWindowTextW(g_status, result->status.c_str());
    SetWindowTextW(g_details, result->details.c_str());
  } else {
    SetWindowTextW(g_status, L"APK inspection completed without a result payload.");
  }
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case WM_CREATE: {
      CreateWindowExW(0, L"STATIC", L"APK Runner — native Windows APK manager (staging only)",
        WS_CHILD | WS_VISIBLE, 20, 16, 720, 26, window, nullptr, nullptr, nullptr);
      CreateWindowExW(0, L"BUTTON", L"Choose APK...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        20, 54, 135, 32, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kChooseButton)), nullptr, nullptr);
      g_path = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"No APK selected",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_READONLY, 170, 58, 620, 24,
        window, nullptr, nullptr, nullptr);
      CreateWindowExW(0, L"BUTTON", L"Inspect APK", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        20, 98, 135, 32, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kInspectButton)), nullptr, nullptr);
      CreateWindowExW(0, L"BUTTON", L"Stage APK (not launch)", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_DISABLED,
        170, 98, 175, 32, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStageButton)), nullptr, nullptr);
      g_status = CreateWindowExW(0, L"STATIC", L"Status: Windows-native host ready. APK execution is not yet integrated.",
        WS_CHILD | WS_VISIBLE, 360, 98, 430, 42, window, nullptr, nullptr, nullptr);
      g_details = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
        20, 150, 770, 390, window, nullptr, nullptr, nullptr);
      return 0;
    }
    case WM_PAINT: {
      PAINTSTRUCT paint{};
      BeginPaint(window, &paint);
      if (g_angle_surface && g_angle_surface->initialized()) {
        try { g_angle_surface->clear(0.08F, 0.09F, 0.12F, 1.0F); g_angle_surface->present(); }
        catch (...) { /* Keep Win32 controls usable if ANGLE loses its context. */ }
      } else if (g_graphics_surface && g_graphics_surface->initialized()) {
        try { g_graphics_surface->clear(0.08F, 0.09F, 0.12F, 1.0F); g_graphics_surface->present(1); }
        catch (...) { /* Keep the host's Win32 controls usable if the graphics device is lost. */ }
      }
      EndPaint(window, &paint);
      return 0;
    }
    case WM_SIZE: {
      const auto width = static_cast<std::uint32_t>(LOWORD(lparam));
      const auto height = static_cast<std::uint32_t>(HIWORD(lparam));
      if (width != 0 && height != 0) {
        try {
          if (g_angle_surface && g_angle_surface->initialized()) g_angle_surface->resize(width, height);
          else if (g_graphics_surface && g_graphics_surface->initialized()) g_graphics_surface->resize(width, height);
        } catch (...) {}
      }
      return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYUP: {
      const bool pressed = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
      const auto repeat = static_cast<std::uint32_t>((static_cast<std::uintptr_t>(lparam) >> 16) & 0x7FFFU);
      try {
        const auto event = atl::input::translate_key(static_cast<std::uint32_t>(wparam), pressed, repeat,
            (GetKeyState(VK_SHIFT) & 0x8000) != 0,
            (GetKeyState(VK_CONTROL) & 0x8000) != 0,
            (GetKeyState(VK_MENU) & 0x8000) != 0);
        (void)g_android_input_events.push(event);
      } catch (const std::invalid_argument&) {
        // Unsupported host keys are not forwarded as unrelated Android keys.
      }
      return (message == WM_SYSKEYDOWN || message == WM_SYSKEYUP)
          ? DefWindowProcW(window, message, wparam, lparam) : 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE: {
      const auto points = MAKEPOINTS(lparam);
      const auto action = message == WM_LBUTTONDOWN ? atl::input::Action::down :
          message == WM_LBUTTONUP ? atl::input::Action::up : atl::input::Action::move;
      if (message != WM_MOUSEMOVE || (wparam & MK_LBUTTON) != 0) {
        const auto event = atl::input::translate_pointer(action, atl::input::Source::mouse,
            static_cast<float>(points.x), static_cast<float>(points.y), 0);
        (void)g_android_input_events.push(event);
      }
      return DefWindowProcW(window, message, wparam, lparam);
    }
    case WM_POINTERDOWN:
    case WM_POINTERUP:
    case WM_POINTERUPDATE: {
      POINTER_INFO pointer{};
      const UINT32 pointer_id = GET_POINTERID_WPARAM(wparam);
      if (GetPointerInfo(pointer_id, &pointer)) {
        POINT position = pointer.ptPixelLocation;
        if (ScreenToClient(window, &position)) {
          const auto action = message == WM_POINTERDOWN ? atl::input::Action::down :
              message == WM_POINTERUP ? atl::input::Action::up : atl::input::Action::move;
          const auto source = pointer.pointerType == PT_TOUCH ? atl::input::Source::touch : atl::input::Source::mouse;
          const auto event = atl::input::translate_pointer(action, source,
              static_cast<float>(position.x), static_cast<float>(position.y), pointer_id);
          (void)g_android_input_events.push(event);
        }
      }
      return 0;
    }
    case WM_COMMAND:
      if (LOWORD(wparam) == kChooseButton && !g_inspection_running) choose_apk(window);
      else if (LOWORD(wparam) == kInspectButton) start_operation(window, false);
      else if (LOWORD(wparam) == kStageButton) start_operation(window, true);
      return 0;
    case kInspectComplete:
      complete_inspection(window, lparam);
      return 0;
    case WM_DESTROY: {
      g_angle_surface.reset();
      g_graphics_surface.reset();
      if (g_inspection_thread.handle != nullptr) {
        try { (void)atl::win::thread_join(g_inspection_thread); } catch (...) {}
        atl::win::thread_close(g_inspection_thread);
      }
      // If completion was queued while the window was closing, reclaim the
      // heap payload because its window message will no longer be dispatched.
      MSG pending{};
      while (PeekMessageW(&pending, window, kInspectComplete, kInspectComplete, PM_REMOVE)) {
        delete reinterpret_cast<InspectResult*>(pending.lParam);
      }
      PostQuitMessage(0);
      return 0;
    }
    default:
      return DefWindowProcW(window, message, wparam, lparam);
  }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
  try {
    (void)atl::win::current_art_pid();
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.lpszClassName = kWindowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_WINDOW + 1));
    if (!RegisterClassW(&wc)) throw std::runtime_error("RegisterClassW failed");

    HWND window = CreateWindowExW(0, kWindowClass, L"APK Runner — Native Windows (APK staging; execution pending)",
      WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 830, 610,
      nullptr, nullptr, instance, nullptr);
    if (window == nullptr) throw std::runtime_error("CreateWindowExW failed");
    ShowWindow(window, show);
    UpdateWindow(window);
    RECT client{};
    if (GetClientRect(window, &client)) {
      const auto width = static_cast<std::uint32_t>(client.right - client.left);
      const auto height = static_cast<std::uint32_t>(client.bottom - client.top);
      try {
        // When ANGLE runtime DLLs are installed beside APK Runner, use their
        // GLES2-on-D3D11 backend. Otherwise retain the native D3D11 host surface.
        g_angle_surface = std::make_unique<atl::win::AngleEglRuntime>();
        g_angle_surface->initialize(window, width, height);
      } catch (const std::exception&) {
        g_angle_surface.reset();
        try {
          g_graphics_surface = std::make_unique<atl::win::D3D11Surface>();
          g_graphics_surface->initialize(window, width, height, true);
        } catch (const std::exception&) {
          g_graphics_surface.reset(); // GDI/Win32 controls remain a fallback.
        }
      }
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
  } catch (const std::exception& error) {
    MessageBoxA(nullptr, error.what(), "APK Runner startup error", MB_OK | MB_ICONERROR);
    return 1;
  }
}
