#include "../src/ka_hx.hpp"
#include <cassert>
#include <functional>
#include <iostream>

using namespace kya::hx;
static bool rejects(const std::function<void()>& action){
    try{action();}catch(const std::runtime_error&){return true;}
    return false;
}
static Function single(std::string second){
    Function f;f.symbol="unit";f.llvm_header="define i64 @unit() {";
    auto& b=f.block("entry");
    b.code.emplace_back("%v1 = add nsw i64 2, 3");
    b.code.emplace_back(std::move(second));
    return f;
}
int main(){
    auto good=single("ret i64 %v1");
    good.verify();good.optimize();
    assert(good.llvm().find("ret i64 5")!=std::string::npos);
    assert(good.text().find("fn 0x40")!=std::string::npos);
    assert(rejects([]{
        auto f=single("%v1 = sub nsw i64 3, 2");
        f.blocks[0].code.emplace_back("ret i64 %v1");f.verify();
    }));
    assert(rejects([]{
        auto f=single("ret i64 %not_defined");f.verify();
    }));
    assert(rejects([]{
        auto f=single("br label %missing");f.verify();
    }));
    assert(rejects([]{
        auto f=single("%v2 = add nsw i64 %v1, 1");f.verify();
    }));
    assert(rejects([]{
        auto f=single("%v2 = add nsw i64 %v1, 1");
        f.blocks[0].code.emplace_back("ret i64 %v2");
        f.blocks[0].code[1]=Inst("%v2 = add nsw i64 %v1, 1");
        f.blocks[0].code[0]=Inst("%v1 = fadd double 2.0, 3.0");
        f.verify();
    }));
    assert(rejects([]{
        Function f;f.symbol="invalid_phi";f.llvm_header="define i1 @invalid_phi() {";
        auto& entry=f.block("entry");entry.code.emplace_back("br label %join");
        auto& join=f.block("join");
        join.code.emplace_back("%v1 = phi i1 [ true, %entry ], [ false, %entry ]");
        join.code.emplace_back("ret i1 %v1");
        f.verify();
    }));
    std::cout<<"KA-HX typed SSA verifier and optimizer: 7 checks passed\n";
}
