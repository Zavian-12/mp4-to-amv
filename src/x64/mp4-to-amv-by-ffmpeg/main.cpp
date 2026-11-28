/**
 * @file    main.cpp
 * @author  Zavian
 * @version v0.0.3
 * @date    20261128
 */




#include "app.hpp"
#include <iostream>
#include "abab.hpp"
#include <chrono>
#include <string>
#include <vector>
#include <windows.h>
#include <cstdlib>
#include <format>
#include <shobjidl.h>
#include <fstream>
#include <filesystem>
#include <shlobj.h>  
#pragma comment(lib, "Shell32.lib")

#ifdef _WIN32
#include <direct.h>
#define GetCurrentDir _getcwd
#else
#include <unistd.h>
#define GetCurrentDir getcwd
#endif


#include <shlwapi.h>



#pragma comment(lib, "Shlwapi.lib")




// ============ 工具函数 ============


bool OpenAndSelectFile(const std::wstring& filePath) {
    // 1. 初始化 COM（若线程已初始化，RPC_E_CHANGED_MODE 也视为可用）
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool bNeedUninit = SUCCEEDED(hr);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        return false;
    }

    bool bResult = false;
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(filePath.c_str());
    if (pidl) {
        // cidl = 0：pidl 即完整项，API 自动打开父目录并选中它
        bResult = SUCCEEDED(SHOpenFolderAndSelectItems(pidl, 0, NULL, 0));
        ILFree(pidl);
    }

    if (bNeedUninit) {
        CoUninitialize();
    }
    return bResult;
}

std::string getCurrentDir() {
    char buffer[1024];
    if (GetCurrentDir(buffer, sizeof(buffer)) != nullptr) {
        return std::string(buffer);
    }
    return "";
}


// UTF-8 std::string 路径 -> std::filesystem::path（Windows 中文路径必需）
static std::filesystem::path Utf8ToPath(const std::string& utf8) {
#if defined(_WIN32)
    if (utf8.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), NULL, 0);
    if (n <= 0) return {};
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), &w[0], n);
    return std::filesystem::path(w);
#else
    return std::filesystem::path(utf8);
#endif
}

// 写入文件，返回是否成功
static bool WriteTextFile(const std::string& utf8Path, const std::string& data) {
    std::ofstream ofs(Utf8ToPath(utf8Path), std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(data.data(), (std::streamsize)data.size());
    ofs.close();
    return (bool)ofs;
}






static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}


std::string WStringToUTF8(const std::wstring& wstr) {
    if (wstr.empty()) return std::string();
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1,
        nullptr, 0, nullptr, nullptr);
    if (len <= 0) return std::string();
    std::string result(len - 1, 0);  // -1 去掉结尾 '\0'
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1,
        &result[0], len, nullptr, nullptr);
    return result;
}

// 从 ffmpeg/ffprobe -version 的输出里提取版本号
static std::string extractVersion(const std::string& output) {
    const std::string key = "version ";
    size_t pos = output.find(key);
    if (pos == std::string::npos) return {};
    pos += key.size();
    size_t end = output.find_first_of(" \r\n\t", pos);
    if (end == std::string::npos) end = output.size();
    return output.substr(pos, end - pos);
}

// ============ 输出文件夹选择 ============

std::wstring SelectFolder() {
    std::wstring result;
    IFileOpenDialog* pDlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr,
        CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDlg));
    if (SUCCEEDED(hr)) {
        DWORD opts;
        pDlg->GetOptions(&opts);
        pDlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);

        hr = pDlg->Show(nullptr);
        if (SUCCEEDED(hr)) {
            IShellItem* pItem = nullptr;
            if (SUCCEEDED(pDlg->GetResult(&pItem))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    result = path;
                    CoTaskMemFree(path);
                }
                pItem->Release();
            }
        }
        pDlg->Release();
    }
    return result;
}

// ============ 文件选择 ============

// 返回 { true, 路径 }  用户选中了文件
// 返回 { false, "" }   用户取消 / 出错 / 缓冲区不足
std::pair<bool, std::string> selectFile() {
    wchar_t szFile[MAX_PATH] = { 0 };

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = nullptr;
    ofn.lpstrTitle = L"选择源文件";
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter =
        L"视频文件（*.mp4;*.mkv;*.avi;*.mov;*.wmv;*.flv;*.webm;*.m4v;*.mpg;*.mpeg;*.ts;*.m2ts;*.3gp;*.ogv;*.rm;*.rmvb;*.asf）\0"
        L"*.mp4;*.mkv;*.avi;*.mov;*.wmv;*.flv;*.webm;*.m4v;*.mpg;*.mpeg;*.ts;*.m2ts;*.3gp;*.ogv;*.rm;*.rmvb;*.mp5;*.asf\0"
        L"所有文件（*.*）\0*.*\0\0";
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_EXPLORER;

    if (GetOpenFileNameW(&ofn) != TRUE)
        return { false, "" };


    return { true, WStringToUTF8(szFile) };
}

// ============ ffmpeg / ffprobe 检测 ============

std::pair<bool, std::string> canRunFFmpeg() {
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0))
        return { false, "" };
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"ffmpeg -version";
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    BOOL ok = CreateProcessW(
        nullptr, cmdBuf.data(),
        nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW,
        nullptr, nullptr, &si, &pi);

    CloseHandle(hWrite);

    if (!ok) { CloseHandle(hRead); return { false, "" }; }

    std::string output;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &n, nullptr) && n > 0)
        output.append(buf, n);
    CloseHandle(hRead);

    DWORD wait = WaitForSingleObject(pi.hProcess, 5000);
    DWORD exitCode = 1;
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 1000);
    }
    else {
        GetExitCodeProcess(pi.hProcess, &exitCode);
    }

    CloseHandle(pi.hProcess); //释放
    CloseHandle(pi.hThread); //释放

    if (exitCode != 0)
        return { false, "" };

    std::string version = extractVersion(output);
    return { !version.empty(), version };
}

std::pair<bool, std::string> canRunFFprobe() {
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0))
        return { false, "" };
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"ffprobe -version";
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    BOOL ok = CreateProcessW(
        nullptr, cmdBuf.data(),
        nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW,
        nullptr, nullptr, &si, &pi);

    CloseHandle(hWrite);

    if (!ok) { CloseHandle(hRead); return { false, "" }; }

    std::string output;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &n, nullptr) && n > 0)
        output.append(buf, n);
    CloseHandle(hRead);

    DWORD wait = WaitForSingleObject(pi.hProcess, 5000);
    DWORD exitCode = 1;
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 1000);
    }
    else {
        GetExitCodeProcess(pi.hProcess, &exitCode);
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (exitCode != 0)
        return { false, "" };

    std::string version = extractVersion(output);
    return { !version.empty(), version };
}

// ============ 主流程 ============

int main() {

    std::string cmd;

    // utf8
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    std::string CurrentDir; 
    CurrentDir = getCurrentDir();

    //版本信息
    std::cout << app.name << " Ver" << app.version
        << " (build:" << app.build << ")" << std::endl;

    // 检测 ffmpeg / ffprobe
    auto [ffOk, ffVer] = canRunFFmpeg();
    auto [fpOk, fpVer] = canRunFFprobe();

    if (!ffOk) {
        std::cout << "FFmpeg 状态异常" << std::endl;
        system("pause");
        return 1;
    }

    std::cout << "FFmpeg 版本 ：" << ffVer << std::endl;
    if (!fpOk) {
        std::cout << "FFprobe 状态异常，本次转码将不会使用进度条" << std::endl;
    }
    else {
        std::cout << "FFprobe 版本 ：" << fpVer << std::endl;
    }


    std::cout << "\n************************************************************\n" << std::endl;

    // 选择源文件
    std::string filename;
    std::string outFolder;
    std::string args= "-version";
    std::string otput;
    // 选择源文件与输出目录
    while (true) {
        HRESULT hr = CoInitialize(nullptr);
        if (FAILED(hr)) {
            std::cerr << "COM 初始化失败!" << std::endl;
            return 1;
        }
        auto [ok, path] = selectFile();
        if (!ok || path.empty()) {
            std::cout << "未选择文件" << std::endl;
            return 1;
        }
        filename = path;
        std::cout << "源文件：" << path << std::endl;
        //COM 初始化
        hr = CoInitialize(nullptr);
        if (FAILED(hr)) {
            std::cerr << "COM 初始化失败!" << std::endl;
            return 1;
        }

        // 选择输出文件夹
        
        while (true) {
            std::wstring folder = SelectFolder();
            if (folder.empty()) {
                std::cout << "未选择，请重新选择输出文件夹" << std::endl;
                continue;
            }
            outFolder = WStringToUTF8(folder);

            break;
        }

        CoUninitialize();

        hr = CoInitialize(nullptr);
        if (FAILED(hr)) {
            std::cerr << "COM 初始化失败!" << std::endl;
            return 1;
        }

        // 1. 提取文件名
        std::filesystem::path srcPath(Utf8ToWide(filename));
        //  std::cout << "filename" << filename << std::endl;测试
        std::string stemName = WStringToUTF8(srcPath.stem().wstring());

        //std::cout << "stemName" << stemName << std::endl;测试

        // 2. 拼接输出绝对路径
        std::string finalOutputPath = "\"" + outFolder + "\\" + stemName + ".amv\"";



        system("cls");
        std::cout << "a ) 分辨率\n    0)120p\n    1)240p\n    2)480p\n    3)120p（竖向）\n    4)240p（竖向）\n    5)480p（竖向） " << std::endl;
        std::cout << "请选择：";
        char iii;
        std::string px;
        std::cin >> iii;
        switch (iii) {
        case '0':
            px = "160:120";
            break;
        case '1':
            px = "320:240";
            break;
        case '2':
            px = "640:480";
            break;        
        case '3':
             px = "120:160";
             break;
        case '4':
             px = "240:320";
             break;
        case '5':
             px = "480:640";
             break;
        default:
            return 1;
        
        }
        
        system("cls");
        std::cout << "b ) 帧率\n    0)25p\n    1)16p\n    2)30p" << std::endl;
        std::cout << "请选择：";
        std::string fps;
        std::string blocksize;
        std::cin >> iii;
        switch (iii) {
        case '0':
            fps = "25";
            blocksize = "882";
            break;
        case '1':
            fps = "16";
            blocksize = "1378";
            break;
        case '2':
            fps = "30";
            blocksize = "735";
            break;
        default:
            return 1;
        }
        system("cls");
        std::cout << "参数：" << px << "@" << fps << "fps"<< std::endl;




        // 3. 拼装 FFmpeg 参数
        // 
        //args = std::format(
        //    R"(-y -i "{}" -vf "scale=640:480:force_original_aspect_ratio=decrease,pad=640:480:(ow-iw)/2:(oh-ih)/2:black" -ar 22050 -ac 1 -r 25 -c:v amv -c:a adpcm_ima_amv -block_size 882 {})",
        //    filename, finalOutputPath);
        ////        args = std::format(
        //    R"(-y -i "{}" -vf "scale=640:480:force_original_aspect_ratio=decrease,pad=640:480:(ow-iw)/2:(oh-ih)/2:black" -strict -1 -ar 22050 -ac 1 -r 25 -fps_mode cfr -pix_fmt yuvj420p -c:v amv -c:a adpcm_ima_amv -block_size 882 "{}")",
        //    filename, finalOutputPath);
        args = std::format(
            R"(-y -i "{}" -vf "scale={}:force_original_aspect_ratio=decrease,pad={}:(ow-iw)/2:(oh-ih)/2:black" -strict -1 -ar 22050 -ac 1 -r {} -fps_mode cfr -pix_fmt yuvj420p -c:v amv -c:a adpcm_ima_amv -block_size {} "{}")",
            filename, px,px,fps,blocksize,finalOutputPath);
        // 注意：此处ffmpeg硬编码22050采样率（单声道44100hz)
        // block_size是 x=22050/fps , 32 <x <8192
        // show两个选项：16/25fps,及对应1378 / 882（必须对应）
        // 再show三个选项120p(160x120),240p(320x240),480p(640x480).160p,320p,640p(竖向的视频)

        
        // std::cout << args;
     

        otput = outFolder + "\\" + stemName + ".amv";
        std::cout << "输出文件夹（输出名称 " << stemName << ".amv）: " << otput << std::endl;
   
        //std::cout << "输出格式："

        std::cout << "确定？(y/n) ";
        std::string ans;
        std::cin >> ans;
        if (ans == "y" || ans == "Y") {
            CoUninitialize();
            break;
        }
        else {
            return 0;
        }
    }
    CoUninitialize();




    system("cls");
    // 执行ffmpeg
    std::string log;
    std::cout << "\x1b[A                                                                ";
    // std::cout << "args:" << args << std::endl;

    auto t0 = std::chrono::steady_clock::now();

    int code = RunFFmpegWithProgress(
        "ffmpeg.exe",
        "ffprobe.exe",
        args,
        [](double percent, double cur, double total) {
            const int bar_width = 50;
            int filled = (int)(percent / 100.0 * bar_width);
            if (filled > bar_width) filled = bar_width;
            if (filled < 0) filled = 0;

            printf("\r[");
            for (int i = 0; i < bar_width; i++) {
                putchar(i < filled ? '=' : ' ');
            }
            printf("] %5.1f%%  (%.1f / %.1f 秒)\033[K", percent, cur, total);
            fflush(stdout);
        },
        &log);
    auto t1 = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    

    
  

    if (code == 0) {
        std::cout << "\n转码成功！" << std::endl;
        std::string ffmpegPath = "ffmpeg.exe";
        std::string ffprobePath = "";                       // 留空 → 自动推断为 C:\tools\ffprobe.exe
        std::string inputFile = filename;

        float frames = GetVideoFrameCount(ffprobePath, ffmpegPath, inputFile);
        std::cout << "总帧数: " << frames << std::endl;     // 例如 总帧数: 7200
        std::cout << "耗时: " << ms << " ms\n";   // 整数毫秒
        
        std::cout << "速度：" << (frames / ms) * 1000.0 << "(frames / second)\n";


        //std::cout <<"otput:" << otput << std::endl;
        OpenAndSelectFile(Utf8ToWide(otput));
    }
    else {
        printf("\n异常退出码: %d\n", code);
    }


    // std::cout << log << std::endl;
    auto now = std::chrono::system_clock::now();
    auto secs = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();  


    std::string fffname = "mp4_to_amv_log_" + std::to_string(secs) + ".log";

    // 绝对路径
    std::string logFullPath = CurrentDir + "\\" + fffname;

    

    if (WriteTextFile(logFullPath, log)) {
        std::cout << "log -> " << logFullPath << std::endl;
    }
    else {
        std::cout << "log failed" << std::endl;
    }

    printf("\n退出码: %d\n", code);
    return 0;
}