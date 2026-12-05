#include "../src/ka_target.hpp"
#include "../src/ka_process.hpp"
#include <cassert>
#include <iostream>
using kya::platform::OS;
int main(){
    using namespace kya::platform;
    assert(classify("x86_64-pc-windows-msvc")==OS::Windows);
    assert(classify("x86_64-w64-mingw32")==OS::Windows);
    assert(classify("aarch64-apple-darwin")==OS::MacOS);
    assert(classify("x86_64-unknown-linux-gnu")==OS::Linux);
    assert(canonical("windows-x64")=="x86_64-pc-windows-msvc");
    assert(canonical("macos-arm64")=="aarch64-apple-darwin");
    assert(executable_suffix(OS::Windows)==".exe");
    assert(object_suffix(OS::Windows)==".obj");
    assert(object_suffix(OS::MacOS)==".o");
    assert(native()==classify(""));
#ifdef _WIN32
    assert(kya::process::quote(LR"(C:\Program Files\Kaeya\)" )==LR"("C:\Program Files\Kaeya\\")");
    assert(kya::process::run({"cmd.exe","/C","exit","7"})==7);
#else
    assert(kya::process::run({"/bin/sh","-c","exit 7"})==7);
#endif
    std::cout<<"13 platform / subprocess checks passed\n";
}
