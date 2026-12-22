#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFWriter.hh>
#include <qpdf/QPDFExc.hh>

#include <string>
#include <process.h>
#include <stdexcept>
#include <cwchar>
#include <shellapi.h>
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Comdlg32.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Gdi32.lib")

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

enum { ID_BROWSE = 101, ID_SHOW, ID_SAVE };

static HWND g_path = nullptr;
static HWND g_pass = nullptr;
static HWND g_status = nullptr;
static bool g_busy = false;
static std::wstring g_cliSource;
static int g_exitCode = 1;
static constexpr UINT WM_WORK = WM_APP + 1;
static HANDLE g_thread = nullptr;
struct Result { bool ok; std::wstring message; };
static Result g_result;

template<class S> struct Secret {
    S value;
    ~Secret() { if (!value.empty()) SecureZeroMemory(value.data(), value.size() * sizeof(typename S::value_type)); }
};


static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) throw std::runtime_error("UTF-8 conversion failed");
    std::string s(n, '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr))
        throw std::runtime_error("UTF-8 conversion failed");
    return s;
}

static std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"Nie można odczytać komunikatu błędu.";
    std::wstring w(n, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n))
        return L"Nie można odczytać komunikatu błędu.";
    return w;
}

static std::wstring GetText(HWND h) {
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring s(len + 1, L'\0');
    s.resize(GetWindowTextW(h, s.data(), len + 1));
    return s;
}

static void Msg(HWND owner, const wchar_t* title, const std::wstring& text, UINT icon) {
    MessageBoxW(owner, text.c_str(), title, MB_OK | icon);
}

// Returns true for encrypted PDFs (including an empty opening password).
// Other errors are reported separately, never mistaken for a password.
static bool NeedsDecryption(const std::wstring& path) {
    try {
        QPDF pdf;
        auto utf8 = ToUtf8(path);
        pdf.processFile(utf8.c_str(), "");
        return pdf.isEncrypted();
    } catch (const QPDFExc& e) {
        if (e.getErrorCode() == qpdf_e_password) return true;
        throw;
    }
}

static bool SelectPdf(HWND hwnd, const std::wstring& path) {
    SetWindowTextW(g_path, L"");
    SetWindowTextW(g_pass, L"");
    try {
        if (!NeedsDecryption(path)) {
            Msg(hwnd, L"Informacja", L"Plik PDF nie jest zaszyfrowany i nie wymaga usuwania hasła.", MB_ICONINFORMATION);
            return false;
        }
        SetWindowTextW(g_path, path.c_str());
        SetFocus(g_pass);
        return true;
    } catch (const std::exception& e) {
        Msg(hwnd, L"Błąd odczytu PDF", FromUtf8(e.what()), MB_ICONERROR);
        return false;
    }
}

static void Browse(HWND hwnd) {
    wchar_t buf[32768] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Pliki PDF (*.pdf)\0*.pdf\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = ARRAYSIZE(buf);
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        SelectPdf(hwnd, buf);
    }
}

static void SetBusy(HWND hwnd, bool busy) {
    g_busy = busy;
    const int ids[] = {ID_BROWSE, ID_SHOW, ID_SAVE, IDCANCEL};
    for (int id : ids) EnableWindow(GetDlgItem(hwnd, id), !busy);
    EnableWindow(g_pass, !busy);
    DragAcceptFiles(hwnd, !busy && g_cliSource.empty());
    SetWindowTextW(g_status, busy ? L"Przetwarzanie PDF…" : L"Gotowy do pracy");
}

static bool Exists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    if (a != INVALID_FILE_ATTRIBUTES) return true;
    DWORD e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return false;
    throw std::runtime_error("Cannot inspect destination file");
}

static bool IsPdf(const std::wstring& path) {
    return path.size() >= 4 && _wcsicmp(path.c_str() + path.size() - 4, L".pdf") == 0;
}

static std::wstring Absolute(const std::wstring& path) {
    DWORD n = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!n) throw std::runtime_error("Cannot resolve path");
    std::wstring out(n, L'\0');
    DWORD got = GetFullPathNameW(path.c_str(), n, out.data(), nullptr);
    if (!got || got >= n) throw std::runtime_error("Cannot resolve path");
    out.resize(got);
    return out;
}

static std::wstring OutputPath(std::wstring path) {
    if (IsPdf(path)) path.resize(path.size() - 4);
    return path + L"_nopassword.pdf";
}

struct FileHandle {
    HANDLE h;
    ~FileHandle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};

static bool SameFile(const std::wstring& a, const std::wstring& b) {
    if (_wcsicmp(a.c_str(), b.c_str()) == 0) return true;
    if (!Exists(b)) return false;
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    FileHandle x{CreateFileW(a.c_str(), 0, share, nullptr, OPEN_EXISTING, 0, nullptr)};
    FileHandle y{CreateFileW(b.c_str(), 0, share, nullptr, OPEN_EXISTING, 0, nullptr)};
    BY_HANDLE_FILE_INFORMATION i{}, j{};
    if (!GetFileInformationByHandle(x.h, &i) || !GetFileInformationByHandle(y.h, &j))
        throw std::runtime_error("Cannot verify file identity");
    return i.dwVolumeSerialNumber == j.dwVolumeSerialNumber &&
           i.nFileIndexHigh == j.nFileIndexHigh && i.nFileIndexLow == j.nFileIndexLow;
}

struct TempFile {
    std::wstring path;
    ~TempFile() { if (!path.empty()) DeleteFileW(path.c_str()); }
};

static Result Process(const std::wstring& src, const std::wstring& dst,
                      const std::string& pw, bool replace) {
    try {
        if (SameFile(src, dst)) return {false, L"Plik docelowy jest plikiem źródłowym."};
        TempFile temp;
        wchar_t name[MAX_PATH + 1]{};
        auto dir = dst.substr(0, dst.find_last_of(L"\\/") + 1);
        if (!GetTempFileNameW(dir.c_str(), L"pdf", 0, name))
            return {false, L"Nie można utworzyć pliku tymczasowego. Kod Windows: " + std::to_wstring(GetLastError())};
        temp.path = name;
        {
            QPDF pdf;
            auto srcU = ToUtf8(src);
            auto tempU = ToUtf8(temp.path);
            pdf.processFile(srcU.c_str(), pw.c_str());
            if (!pdf.isEncrypted()) return {false, L"Plik PDF nie jest zaszyfrowany. Nie utworzono kopii."};
            QPDFWriter writer(pdf, tempU.c_str());
            writer.setPreserveEncryption(false);
            writer.write();
        }
        {
            QPDF check;
            auto tempU = ToUtf8(temp.path);
            check.processFile(tempU.c_str());
            if (check.isEncrypted()) return {false, L"Wynik nadal jest zaszyfrowany."};
        }
        if (SameFile(src, dst)) return {false, L"Plik docelowy wskazuje na źródło."};
        if (!MoveFileExW(temp.path.c_str(), dst.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
            return {false, L"Nie można przenieść wyniku. Kod Windows: " + std::to_wstring(GetLastError())};
        temp.path.clear();
        return {true, L"Zapisano plik bez hasła:\n" + dst};
    } catch (const QPDFExc& e) {
        if (e.getErrorCode() == qpdf_e_password) return {false, L"Nieprawidłowe hasło."};
        return {false, FromUtf8(e.what())};
    } catch (const std::exception& e) {
        return {false, FromUtf8(e.what())};
    }
}

struct Job {
    HWND hwnd;
    std::wstring src, dst;
    Secret<std::string> pw;
    bool replace;
};

static unsigned __stdcall Worker(void* arg) {
    Job* job = static_cast<Job*>(arg);
    HWND hwnd = job->hwnd;
    try { g_result = Process(job->src, job->dst, job->pw.value, job->replace); }
    catch (...) { g_result.ok = false; g_result.message.clear(); }
    delete job;
    PostMessageW(hwnd, WM_WORK, 0, 0);
    return 0;
}

static void DoSave(HWND hwnd) {
    if (g_busy) return;
    std::wstring src = GetText(g_path);
    if (src.empty()) {
        Msg(hwnd, L"Brak pliku", L"Najpierw wybierz plik PDF.", MB_ICONWARNING);
        return;
    }

    std::wstring dst;
    try {
    dst = OutputPath(src);
    if (g_cliSource.empty()) {
        std::wstring suggested = dst;
        wchar_t buf[32768] = L"";
        wcsncpy_s(buf, suggested.c_str(), _TRUNCATE);
    
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"Pliki PDF (*.pdf)\0*.pdf\0";
        ofn.lpstrFile = buf;
        ofn.nMaxFile = ARRAYSIZE(buf);
        ofn.lpstrDefExt = L"pdf";
        ofn.lpstrTitle = L"Zapisz jako";
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&ofn)) return;
    
        dst = buf;
    }
    if (_wcsicmp(dst.c_str(), src.c_str()) == 0) {
        Msg(hwnd, L"Błąd", L"Wybierz inną nazwę niż plik źródłowy.", MB_ICONERROR);
        return;
    }

        src = Absolute(src);
        dst = Absolute(dst);
        if (SameFile(src, dst)) {
            Msg(hwnd, L"Błąd", L"Wybierz inny plik docelowy.", MB_ICONERROR);
            return;
        }
        bool replace = Exists(dst);
        if (replace && MessageBoxW(hwnd, L"Zastąpić istniejący plik docelowy?", L"Potwierdzenie", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        Secret<std::wstring> wide{GetText(g_pass)};
        auto* job = new Job{hwnd, src, dst, {ToUtf8(wide.value)}, replace};
        SetBusy(hwnd, true);
        g_thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Worker, job, 0, nullptr));
        if (!g_thread) {
            delete job;
            throw std::runtime_error("Nie można uruchomić wątku.");
        }
        SetWindowTextW(g_pass, L"");
        SendMessageW(GetDlgItem(hwnd, ID_SHOW), BM_SETCHECK, BST_UNCHECKED, 0);
        SendMessageW(g_pass, EM_SETPASSWORDCHAR, L'\u25CF', 0);
    } catch (const std::exception& e) {
        SetBusy(hwnd, false);
        Msg(hwnd, L"Błąd", FromUtf8(e.what()), MB_ICONERROR);
    }
}

static HWND Make(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                 int x, int y, int w, int h, int id = 0, DWORD exStyle = 0) {
    HWND c = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (!c) return nullptr;
    SendMessageW(c, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    return c;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            bool cli = !g_cliSource.empty();
            Make(hwnd, L"STATIC", L"Plik PDF:", 0, 15, 15, 200, 18);
            g_path = Make(hwnd, L"EDIT", g_cliSource.c_str(), ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP,
                          15, 36, cli ? 410 : 290, 24, 0, WS_EX_CLIENTEDGE);
            if (!cli) Make(hwnd, L"BUTTON", L"Wybierz…", BS_PUSHBUTTON | WS_TABSTOP, 315, 35, 110, 26, ID_BROWSE);
            Make(hwnd, L"STATIC", cli ? L"Podaj hasło:" : L"Hasło:", 0, 15, 76, 200, 18);
            g_pass = Make(hwnd, L"EDIT", L"", ES_PASSWORD | ES_AUTOHSCROLL | WS_TABSTOP, 15, 97, 290, 24, 0, WS_EX_CLIENTEDGE);
            Make(hwnd, L"BUTTON", L"Pokaż", BS_AUTOCHECKBOX | WS_TABSTOP, 315, 97, 110, 24, ID_SHOW);
            Make(hwnd, L"BUTTON", cli ? L"OK" : L"Zapisz bez hasła", BS_DEFPUSHBUTTON | WS_TABSTOP,
                 cli ? 215 : 15, 140, cli ? 100 : 410, 32, ID_SAVE);
            if (cli) Make(hwnd, L"BUTTON", L"Anuluj", BS_PUSHBUTTON | WS_TABSTOP, 325, 140, 100, 32, IDCANCEL);
            g_status = Make(hwnd, L"STATIC", L"Gotowy do pracy", 0, 15, 182, 410, 22);
            if (!g_path || !g_pass || !g_status || !GetDlgItem(hwnd, ID_SAVE) || !GetDlgItem(hwnd, ID_SHOW) ||
                !GetDlgItem(hwnd, cli ? IDCANCEL : ID_BROWSE)) return -1;
            DragAcceptFiles(hwnd, !cli);
            return 0;
        }

        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wp);
            if (!g_busy && DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) == 1) {
                UINT n = DragQueryFileW(drop, 0, nullptr, 0);
                std::wstring path(n + 1, L'\0');
                path.resize(DragQueryFileW(drop, 0, path.data(), n + 1));
                if (IsPdf(path)) {
                    SelectPdf(hwnd, path);
                } else Msg(hwnd, L"Błąd", L"Wybierz plik PDF.", MB_ICONWARNING);
            }
            DragFinish(drop);
            return 0;
        }
        case WM_WORK:
            if (g_thread) {
                WaitForSingleObject(g_thread, INFINITE);
                CloseHandle(g_thread);
                g_thread = nullptr;
                const Result& result = g_result;
                SetBusy(hwnd, false);
                Msg(hwnd, result.ok ? L"Gotowe" : L"Błąd", result.message.empty() ? L"Nieznany błąd przetwarzania." : result.message,
                    result.ok ? MB_ICONINFORMATION : MB_ICONERROR);
                if (result.ok && !g_cliSource.empty()) {
                    g_exitCode = 0;
                    DestroyWindow(hwnd);
                    return 0;
                }
                SetFocus(g_pass);
            }
            return 0;
        case WM_CLOSE:
            if (g_busy) return 0;
            DestroyWindow(hwnd);
            return 0;
        case WM_COMMAND:
            if (g_busy) return 0;
            switch (LOWORD(wp)) {
                case ID_BROWSE:
                    Browse(hwnd);
                    break;
                case ID_SHOW: {
                    bool show = SendMessageW((HWND)lp, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    SendMessageW(g_pass, EM_SETPASSWORDCHAR, show ? 0 : (WPARAM)L'\u25CF', 0);
                    InvalidateRect(g_pass, nullptr, TRUE);
                    break;
                }
                case IDCANCEL:
                    if (!g_cliSource.empty()) DestroyWindow(hwnd);
                    break;
                case IDOK:
                case ID_SAVE:
                    DoSave(hwnd);
                    break;
            }
            return 0;

        case WM_DESTROY:
            PostQuitMessage(g_cliSource.empty() ? 0 : g_exitCode);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    InitCommonControls();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    std::wstring argument = argc == 2 ? argv[1] : L"";
    LocalFree(argv);
    if (argc > 1) {
        try {
            if (argc != 2 || argument.empty()) {
                Msg(nullptr, L"Użycie", L"mojprogram.exe \"plik.pdf\"", MB_ICONWARNING);
                return 1;
            }
            auto path = Absolute(argument);
            DWORD attrs = GetFileAttributesW(path.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) || !IsPdf(path)) {
                Msg(nullptr, L"Błąd", L"Nie znaleziono pliku PDF:\n" + path, MB_ICONERROR);
                return 1;
            }
            if (!NeedsDecryption(path)) {
                Msg(nullptr, L"Informacja", L"Plik PDF nie jest zaszyfrowany i nie wymaga usuwania hasła.", MB_ICONINFORMATION);
                return 0;
            }
            g_cliSource = path;
        } catch (const std::exception& e) {
            Msg(nullptr, L"Błąd", FromUtf8(e.what()), MB_ICONERROR);
            return 1;
        }
    }


    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"OdblokujPDFWnd";
    if (!RegisterClassW(&wc)) return 1;

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r{0, 0, 440, 215};
    AdjustWindowRect(&r, style, FALSE);

    HWND hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, g_cliSource.empty() ? L"Usuwanie hasła z PDF" : L"Podaj hasło", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, nShow);
    if (!g_cliSource.empty()) SetFocus(g_pass);

    MSG m{};
    BOOL status;
    while ((status = GetMessageW(&m, nullptr, 0, 0)) > 0) {
        if (!g_cliSource.empty() && m.message == WM_KEYDOWN && (m.hwnd == hwnd || IsChild(hwnd, m.hwnd))) {
            if (m.wParam == VK_ESCAPE) { SendMessageW(hwnd, WM_COMMAND, IDCANCEL, 0); continue; }
            if (m.wParam == VK_RETURN && m.hwnd == g_pass) { SendMessageW(hwnd, WM_COMMAND, ID_SAVE, 0); continue; }
        }
        if (!IsDialogMessageW(hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    return status == -1 ? 1 : (int)m.wParam;
}
