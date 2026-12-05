#pragma once
// Target platform policy lives outside the frontend and neutral KA-HX IR.
// Triple interpretation does not change serialized .khex or semantic operations.
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <stdexcept>

namespace kya::platform {
enum class OS { Linux, Windows, MacOS, Other };
inline std::string lower(std::string s){std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return s;}
inline bool has(const std::string& t,std::string_view s){return t.find(s)!=std::string::npos;}
inline OS native() {
#if defined(_WIN32)
    return OS::Windows;
#elif defined(__APPLE__)
    return OS::MacOS;
#elif defined(__linux__)
    return OS::Linux;
#else
    return OS::Other;
#endif
}
inline OS classify(std::string triple){
    if(triple.empty())return native();
    triple=lower(triple);
    if(has(triple,"windows")||has(triple,"mingw"))return OS::Windows;
    if(has(triple,"darwin")||has(triple,"apple")||has(triple,"macos"))return OS::MacOS;
    if(has(triple,"linux"))return OS::Linux;
    return OS::Other;
}
inline std::string canonical(std::string triple){
    if(triple=="windows-x64")return "x86_64-pc-windows-msvc";
    if(triple=="windows-arm64")return "aarch64-pc-windows-msvc";
    if(triple=="windows-mingw-x64")return "x86_64-w64-windows-gnu";
    if(triple=="macos-x64")return "x86_64-apple-darwin";
    if(triple=="macos-arm64")return "aarch64-apple-darwin";
    if(triple=="linux-x64")return "x86_64-unknown-linux-gnu";
    if(triple=="linux-arm64")return "aarch64-unknown-linux-gnu";
    return triple;
}
inline bool windows_msvc(const std::string& triple){auto t=lower(triple);return classify(t)==OS::Windows && has(t,"msvc");}
inline bool windows_gnu(const std::string& triple){auto t=lower(triple);return classify(t)==OS::Windows && (has(t,"gnu")||has(t,"mingw"));}
inline bool is_cross_os(const std::string& triple){return !triple.empty()&&classify(triple)!=native();}
inline std::string executable_suffix(OS os){return os==OS::Windows?".exe":"";}
inline std::string object_suffix(OS os){return os==OS::Windows?".obj":".o";}
inline std::string platform_name(OS os){switch(os){case OS::Linux:return "Linux";case OS::Windows:return "Windows";case OS::MacOS:return "macOS";default:return "unknown";}}
inline const char* target_catalog(){return R"(Kaeya supported platform presets (native linking requires the matching SDK/CRT):
  windows-x64        x86_64-pc-windows-msvc       PE32+ / COFF
  windows-arm64      aarch64-pc-windows-msvc      PE32+ / COFF
  windows-mingw-x64  x86_64-w64-windows-gnu       PE32+ / COFF
  macos-x64          x86_64-apple-darwin         Mach-O
  macos-arm64        aarch64-apple-darwin        Mach-O
  linux-x64          x86_64-unknown-linux-gnu    ELF
  linux-arm64        aarch64-unknown-linux-gnu   ELF
  Any other Clang target triple may be used for object-only compilation.
  Windows: native Visual Studio/Windows SDK or compatible MinGW toolchain.
  macOS: native Xcode Command Line Tools or licensed macOS SDK (--sdk PATH).
)";}
} // namespace kya::platform
