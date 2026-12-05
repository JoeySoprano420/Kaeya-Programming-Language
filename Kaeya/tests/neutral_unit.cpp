#include "../src/ka_neutral.hpp"
#include <cassert>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
using namespace kya::neutral;
static bool rejects(const std::function<void()>& f){try{f();}catch(const std::runtime_error&){return true;}return false;}
static Value lit(Type ty,std::string s){return {ty,"imm",std::move(s),{}};}
int main(int argc,char** argv){
    Module m;Builder b(m);
    b.function("main",Type::I32).block("entry");
    auto total=b.binary("add","sum",lit(Type::I32,"2"),lit(Type::I32,"3"));
    b.ret(total);
    m.verify();
    const auto text=m.encode();const auto loaded=Module::decode(text);
    assert(loaded.encode()==text);
    assert(loaded.llvm().find("add i32 2, 3")!=std::string::npos);
    assert(rejects([&]{auto broken=loaded;broken.funcs[0].blocks[0].ops.pop_back();broken.verify();}));
    assert(rejects([&]{auto broken=loaded;broken.funcs[0].blocks[0].ops[0].args[0].ty=Type::F64;broken.verify();}));
    assert(rejects([&]{auto broken=loaded;broken.funcs[0].blocks[0].ops[0].args[0].text="0\nret i32 99";broken.verify();}));
    assert(rejects([&]{auto broken=loaded;broken.funcs[0].blocks[0].ops[1].args[0].text="missing";broken.verify();}));
    assert(rejects([&]{auto broken=loaded;broken.funcs[0].blocks[0].ops[0].def="sum";broken.funcs[0].blocks[0].ops.insert(broken.funcs[0].blocks[0].ops.begin(),broken.funcs[0].blocks[0].ops[0]);broken.verify();}));
    assert(rejects([&]{auto broken=text;auto p=broken.find("0x15");assert(p!=std::string::npos);broken.replace(p,4,"0xFF");(void)Module::decode(broken);}));
    assert(rejects([&]{(void)Module::decode("KHEX 3\nBLOCK \"entry\"\n");}));
    assert(rejects([&]{(void)Module::decode("KHEX 99\n");}));
    if(argc>1){std::ofstream out(argv[1],std::ios::binary);out<<text;if(!out)return 2;}
    std::cout<<"KA-HX/0.3 neutral typed builder, round-trip and verifier: 8 checks passed\n";
}
