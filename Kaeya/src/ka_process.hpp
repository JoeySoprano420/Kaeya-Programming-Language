#pragma once
// Host-native subprocess execution; no shell or platform-specific quoting leaks.
// Paths containing spaces and user-supplied compiler arguments are passed as data.
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kya::process {
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
#ifdef _WIN32
inline std::wstring wide(const std::string& utf8) {
    if(utf8.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.c_str(),-1,nullptr,0);
    if(n==0)throw Error("invalid UTF-8 argument for Windows process");
    std::wstring w(static_cast<size_t>(n),L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.c_str(),-1,w.data(),n))
        throw Error("cannot convert Windows process argument");
    w.pop_back();return w;
}
// Microsoft's C runtime argv quoting protocol (backslashes before quotes and trailing slashes).
inline std::wstring quote(const std::wstring& s) {
    if(s.find_first_of(L" \t\n\v\"")==std::wstring::npos && !s.empty())return s;
    std::wstring out=L"\"";
    size_t slashes=0;
    for(wchar_t ch:s){
        if(ch==L'\\'){++slashes;continue;}
        if(ch==L'"'){out.append(slashes*2+1,L'\\');out+=L'"';slashes=0;continue;}
        out.append(slashes,L'\\');slashes=0;out+=ch;
    }
    out.append(slashes*2,L'\\');out+=L'"';return out;
}
inline int run(const std::vector<std::string>& args) {
    if(args.empty())throw Error("empty Windows process command");
    std::wstring command;
    for(const auto& a:args){if(!command.empty())command+=L' ';command+=quote(wide(a));}
    std::vector<wchar_t> mutableCommand(command.begin(),command.end());mutableCommand.push_back(L'\0');
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(nullptr,mutableCommand.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))
        throw Error("CreateProcessW failed for "+args.front()+" (Windows error "+std::to_string(GetLastError())+")");
    CloseHandle(pi.hThread);
    const DWORD wait=WaitForSingleObject(pi.hProcess,INFINITE);
    DWORD status=0;
    if(wait!=WAIT_OBJECT_0||!GetExitCodeProcess(pi.hProcess,&status)){
        CloseHandle(pi.hProcess);throw Error("cannot wait for Windows child process");
    }
    CloseHandle(pi.hProcess);return static_cast<int>(status);
}
#else
inline int run(const std::vector<std::string>& args) {
    if(args.empty())throw Error("empty POSIX process command");
    std::vector<char*> argv;
    for(const auto& s:args)argv.push_back(const_cast<char*>(s.c_str()));
    argv.push_back(nullptr);
    pid_t pid=fork();
    if(pid<0)throw Error(std::string("fork failed: ")+std::strerror(errno));
    if(pid==0){execvp(argv[0],argv.data());std::fprintf(stderr,"Kaeya: exec %s: %s\n",argv[0],std::strerror(errno));_exit(127);}
    int status=0;
    while(waitpid(pid,&status,0)==-1){if(errno!=EINTR)throw Error(std::string("waitpid failed: ")+std::strerror(errno));}
    if(WIFEXITED(status))return WEXITSTATUS(status);
    if(WIFSIGNALED(status))return 128+WTERMSIG(status);
    return 1;
}
#endif
} // namespace kya::process
