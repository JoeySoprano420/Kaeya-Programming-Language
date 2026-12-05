#pragma once
// KA-HX/0.3: target-neutral typed operations, independently serializable and
// assembled. LLVM is one replaceable backend, not the serialized language.
#include <algorithm>
#include <bit>
#include <limits>
#include <cctype>
#include <cstdint>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kya::neutral {
struct Error : std::runtime_error {using std::runtime_error::runtime_error;};
inline std::string trim(std::string s){auto a=s.find_first_not_of(" \t\r\n");return a==std::string::npos?"":s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);}
inline bool start(std::string_view s,std::string_view p){return s.starts_with(p);}
inline std::vector<std::string> split(std::string s,char delimiter=','){
    std::vector<std::string> out;size_t left=0;int square=0,round=0;
    for(size_t i=0;i<s.size();++i){if(s[i]=='[')++square;else if(s[i]==']')--square;
        else if(s[i]=='(')++round;else if(s[i]==')')--round;
        else if(s[i]==delimiter&&square==0&&round==0){out.push_back(trim(s.substr(left,i-left)));left=i+1;}}
    out.push_back(trim(s.substr(left)));return out;
}
enum class Type : unsigned char { Void, I1, I32, I64, F64, Ptr, Tagged };
inline std::string type_name(Type t){switch(t){case Type::Void:return "void";case Type::I1:return "i1";case Type::I32:return "i32";case Type::I64:return "i64";case Type::F64:return "f64";case Type::Ptr:return "ptr";case Type::Tagged:return "tagged";}throw Error("unknown neutral type");}
inline Type type(std::string_view s){if(s=="void")return Type::Void;if(s=="i1")return Type::I1;
    if(s=="i32")return Type::I32;if(s=="i64")return Type::I64;
    if(s=="f64"||s=="double")return Type::F64;if(s=="ptr")return Type::Ptr;
    if(s=="tagged"||s=="%Val")return Type::Tagged;
    throw Error("unknown KA-HX type: "+std::string(s));}
inline std::string llvm_type(Type t){return t==Type::F64?"double":t==Type::Tagged?"%Val":type_name(t);}
inline bool ident(std::string_view s){if(s.empty()||!(std::isalpha(static_cast<unsigned char>(s.front()))||s.front()=='_'||s.front()=='.'))return false;
    for(char c:s)if(!(std::isalnum(static_cast<unsigned char>(c))||c=='_'||c=='.'))return false;
    return true;}
struct Value {
    Type ty=Type::Void;
    std::string kind; // reg / imm / global / block; never LLVM syntax
    std::string text;
    std::string incoming; // predecessor label, only for phi values
    std::string llvm()const{if(kind=="reg"||kind=="block")return "%"+text;if(kind=="global")return "@"+text;if(kind=="imm")return text;throw Error("invalid operand kind: "+kind);}
};
inline Value val(Type t,std::string token){token=trim(token);
    if(token.empty())throw Error("empty KA-HX operand");
    if(token[0]=='%')return {t,"reg",token.substr(1),{}};
    if(token[0]=='@')return {t,"global",token.substr(1),{}};
    return {t,"imm",token,{}};
}
inline Value block(std::string name){if(start(name,"%"))name.erase(0,1);return {Type::Void,"block",std::move(name),{}};}
inline std::pair<Type,std::string> typed(std::string s){s=trim(s);auto at=s.find(' ');if(at==std::string::npos)throw Error("expected typed operand: "+s);
    return {type(s.substr(0,at)),trim(s.substr(at+1))};}
inline Value argument(std::string s){auto [t,v]=typed(s);return val(t,v);}
struct Op {
    std::string code;       // abstract semantic opcode (e.g. add, load, call, ptr.add)
    std::string def;        // SSA name without a target prefix
    Type result=Type::Void;
    std::string aux;        // e.g. cmp predicate, callee symbol, allocated type
    std::string flags;      // nsw, fast, etc; all explicitly validated
    int align=0;
    std::vector<Value> args;
    bool terminal()const{return code=="br"||code=="ret"||code=="unreachable";}
};
struct Block{std::string name;std::vector<Op> ops;};
struct Function{std::string name;Type result=Type::Void;std::vector<std::pair<std::string,Type>> params;std::vector<Block> blocks;};
struct Extern{std::string name;Type result=Type::Void;std::vector<Type> params;};
struct Global{std::string name;std::string bytes;};
struct Module {
    std::vector<Extern> externs;std::vector<Global> globals;std::vector<Function> funcs;
    void verify() const;
    std::string encode() const;
    static Module decode(const std::string&);
    std::string llvm() const;
};
// Public typed builder: constructs KA-HX operations without needing a target
// ABI, an LLVM textual grammar, or the .kya frontend.
class Builder{
    Module& mod;Function* func=nullptr;Block* current=nullptr;
public:
    explicit Builder(Module& m):mod(m){}
    Builder& function(std::string name,Type ret,std::vector<std::pair<std::string,Type>> params={}){
        mod.funcs.push_back({std::move(name),ret,std::move(params),{}});
        func=&mod.funcs.back();current=nullptr;return *this;
    }
    Builder& block(std::string name){if(!func)throw Error("KA-HX builder: no active function");func->blocks.push_back({std::move(name),{}});current=&func->blocks.back();return *this;}
    Value emit(Op op){if(!current)throw Error("KA-HX builder: no active block");Value result{op.result,"reg",op.def,{}};
        current->ops.push_back(std::move(op));return result;}
    Value binary(std::string op,std::string dest,Value left,Value right,std::string flags={}){
        if(left.ty!=right.ty||left.ty==Type::Void)throw Error("KA-HX binary operand types differ");
        auto t=left.ty;return emit({std::move(op),std::move(dest),t,{},std::move(flags),0,{std::move(left),std::move(right)}});
    }
    Value compare(std::string pred,std::string dest,Value left,Value right,bool floating=false){
        if(left.ty!=right.ty)throw Error("KA-HX comparison operand types differ");
        return emit({floating?"fcmp":"icmp",std::move(dest),Type::I1,std::move(pred),{},0,{std::move(left),std::move(right)}});
    }
    Value call(std::string dest,Type result,std::string function,std::vector<Value> args={}){
        return emit({"call",std::move(dest),result,std::move(function),{},0,std::move(args)});
    }
    Value stack(std::string dest,Type element){return emit({"alloca",std::move(dest),Type::Ptr,type_name(element),{},0,{}});}
    Value load(std::string dest,Type result,Value ptr,int alignment=0){return emit({"load",std::move(dest),result,{}, {},alignment,{std::move(ptr)}});}
    void store(Value v,Value ptr,int alignment=0){emit({"store",{},Type::Void,{}, {},alignment,{std::move(v),std::move(ptr)}});}
    void jump(std::string name){emit({"br",{},Type::Void,{}, {},0,{neutral::block(std::move(name))}});}
    void branch(Value condition,std::string yes,std::string no){emit({"br",{},Type::Void,{}, {},0,{std::move(condition),neutral::block(std::move(yes)),neutral::block(std::move(no))}});}
    void ret(Value v){emit({"ret",{},Type::Void,{}, {},0,{std::move(v)}});}
    void ret_void(){emit({"ret",{},Type::Void,{}, {},0,{}});}
    void unreachable(){emit({"unreachable",{},Type::Void,{}, {},0,{}});}
    Value select(std::string dest,Value test,Value yes,Value no){
        if(test.ty!=Type::I1||yes.ty!=no.ty)throw Error("select requires i1 and two matching values");
        auto t=yes.ty;return emit({"select",std::move(dest),t,{}, {},0,{std::move(test),std::move(yes),std::move(no)}});
    }
    Value phi(std::string dest,Type result,std::vector<Value> incoming){
        for(const auto& value:incoming)if(value.ty!=result||value.incoming.empty())throw Error("phi requires typed values and predecessor labels");
        return emit({"phi",std::move(dest),result,{}, {},0,std::move(incoming)});
    }
    Value cast(std::string op,std::string dest,Value from,Type to){
        return emit({std::move(op),std::move(dest),to,{}, {},0,{std::move(from)}});
    }
    Value field(std::string dest,Value aggregate,unsigned index){
        return emit({"extract",std::move(dest),Type::I64,std::to_string(index),{},0,{std::move(aggregate)}});
    }
    Value set_field(std::string dest,Value aggregate,Value value,unsigned index){
        return emit({"insert",std::move(dest),Type::Tagged,std::to_string(index),{},0,{std::move(aggregate),std::move(value)}});
    }
    Value ptr_add(std::string dest,Value ptr,Value bytes){
        return emit({"ptr.add",std::move(dest),Type::Ptr,{}, {},0,{std::move(ptr),std::move(bytes)}});
    }
    Value string_addr(std::string dest,std::string global){
        return emit({"global.addr",std::move(dest),Type::Ptr,std::move(global),{},0,{}});
    }
};
inline unsigned opid(std::string_view s){static const std::vector<std::string> ops={"alloca","load","store","ptr.add","global.addr", "add","sub","mul","sdiv","srem","fadd","fsub","fmul","fdiv","fneg","xor","and","icmp","fcmp","phi","select","call","br","ret","unreachable","insert","extract","bitcast","zext","sext","trunc","sitofp","fptosi","ptrtoint","inttoptr","assume","expect","pow"};
    auto it=std::find(ops.begin(),ops.end(),s);if(it==ops.end())throw Error("unsupported KA-HX operation: "+std::string(s));return 0x10+static_cast<unsigned>(it-ops.begin());}
inline std::string hex(const std::string& raw){static constexpr char digits[]="0123456789ABCDEF";std::string s;for(unsigned char b:raw){s+=digits[b>>4];s+=digits[b&15];}return s;}
inline std::string unhex(std::string_view str){if(str.size()%2)throw Error("invalid hex length");std::string s;
    auto nib=[](char c)->int{if(c>='0'&&c<='9')return c-'0';if(c>='A'&&c<='F')return c-'A'+10;if(c>='a'&&c<='f')return c-'a'+10;throw Error("non-hex digit");};
    for(size_t i=0;i<str.size();i+=2)s+=static_cast<char>(nib(str[i])*16+nib(str[i+1]));return s;}
inline std::string Module::encode()const{
    verify();std::ostringstream os;os<<"KHEX 3\n";
    for(const auto& g:globals)os<<"GLOBAL "<<std::quoted(g.name)<<" "<<std::quoted(hex(g.bytes))<<"\n";
    for(const auto& e:externs){os<<"EXTERN "<<std::quoted(e.name)<<" "<<type_name(e.result)<<" "<<e.params.size();for(auto t:e.params)os<<" "<<type_name(t);os<<"\n";}
    for(const auto& f:funcs){os<<"FUNC "<<std::quoted(f.name)<<" "<<type_name(f.result)<<" "<<f.params.size();
        for(const auto& [p,t]:f.params)os<<" "<<std::quoted(p)<<" "<<type_name(t);os<<"\n";
        for(const auto& b:f.blocks){os<<"BLOCK "<<std::quoted(b.name)<<"\n";
            for(const auto& o:b.ops){os<<"OP 0x"<<std::hex<<std::uppercase<<std::setw(2)<<std::setfill('0')<<opid(o.code)<<std::dec<<std::setfill(' ')<<" "
                <<std::quoted(o.code)<<" "<<std::quoted(o.def)<<" "<<type_name(o.result)<<" "<<std::quoted(o.aux)<<" "<<std::quoted(o.flags)<<" "<<o.align<<" "<<o.args.size();
                for(const auto& a:o.args)os<<" "<<type_name(a.ty)<<" "<<std::quoted(a.kind)<<" "<<std::quoted(a.text)<<" "<<std::quoted(a.incoming);
                os<<"\n";}
        }os<<"END\n";
    }return os.str();
}
inline void noextra(std::istringstream& ss,const std::string& kind){std::string t;if(ss>>t)throw Error("unexpected extra input in "+kind);}
inline Module Module::decode(const std::string& text){
    std::istringstream in(text);std::string s;Module m;Function* f=nullptr;Block* b=nullptr;bool magic=false;size_t row=0;
    while(std::getline(in,s)){++row;s=trim(s);if(s.empty()||start(s,"#"))continue;std::istringstream line(s);std::string kind;line>>kind;
        try{
            if(kind=="KHEX"){int version=0;if(magic||!(line>>version)||version!=3)throw Error("expected KHEX 3 header");magic=true;noextra(line,"header");continue;}
            if(!magic)throw Error("missing KHEX 3 header");
            if(kind=="GLOBAL"){if(f)throw Error("GLOBAL inside function");Global g;if(!(line>>std::quoted(g.name)))throw Error("invalid GLOBAL name");std::string data;if(!(line>>std::quoted(data)))throw Error("invalid GLOBAL bytes");g.bytes=unhex(data);m.globals.push_back(std::move(g));}
            else if(kind=="EXTERN"){if(f)throw Error("EXTERN inside function");Extern e;std::string ret;size_t n=0;if(!(line>>std::quoted(e.name)>>ret>>n)||n>1024)throw Error("invalid EXTERN");e.result=type(ret);for(size_t i=0;i<n;i++){std::string t;if(!(line>>t))throw Error("truncated EXTERN types");e.params.push_back(type(t));}m.externs.push_back(std::move(e));}
            else if(kind=="FUNC"){if(f)throw Error("nested FUNC");Function fn;std::string ret;size_t n=0;if(!(line>>std::quoted(fn.name)>>ret>>n)||n>1024)throw Error("invalid FUNC");fn.result=type(ret);
                for(size_t i=0;i<n;i++){std::string p,t;if(!(line>>std::quoted(p)>>t))throw Error("truncated FUNC parameters");fn.params.emplace_back(p,type(t));}m.funcs.push_back(std::move(fn));f=&m.funcs.back();b=nullptr;}
            else if(kind=="BLOCK"){if(!f)throw Error("BLOCK outside FUNC");std::string label;if(!(line>>std::quoted(label)))throw Error("missing BLOCK label");f->blocks.push_back({label,{}});b=&f->blocks.back();}
            else if(kind=="OP"){if(!b)throw Error("OP outside BLOCK");std::string id,rt;Op o;size_t n=0;
                if(!(line>>id>>std::quoted(o.code)>>std::quoted(o.def)>>rt>>std::quoted(o.aux)>>std::quoted(o.flags)>>o.align>>n)||n>65536)throw Error("invalid OP");o.result=type(rt);
                std::ostringstream expected;expected<<"0x"<<std::hex<<std::uppercase<<std::setw(2)<<std::setfill('0')<<opid(o.code);
                if(id!=expected.str())throw Error("OP hexadecimal opcode mismatch");
                for(size_t i=0;i<n;i++){std::string t;Value v;if(!(line>>t>>std::quoted(v.kind)>>std::quoted(v.text)>>std::quoted(v.incoming)))throw Error("truncated operand");v.ty=type(t);o.args.push_back(std::move(v));}b->ops.push_back(std::move(o));}
            else if(kind=="END"){if(!f)throw Error("END without FUNC");f=nullptr;b=nullptr;}
            else throw Error("unknown .khex directive: "+kind);
            noextra(line,kind);
        }catch(const Error& e){throw Error(".khex line "+std::to_string(row)+": "+e.what());}
    }
    if(!magic||f)throw Error("incomplete .khex module");m.verify();return m;
}
inline std::string Module::llvm()const{
    verify();std::ostringstream out;out<<"; KA-HX/0.3 target-neutral operation assembly -> LLVM backend\n%Val = type { i64, i64 }\n";
    for(const auto& e:externs){out<<"declare "<<llvm_type(e.result)<<" @"<<e.name<<"(";
        for(size_t i=0;i<e.params.size();++i){if(i)out<<", ";out<<llvm_type(e.params[i]);}out<<")\n";}
    const auto hasExtern=[&](std::string_view n){return std::any_of(externs.begin(),externs.end(),[&](const Extern& e){return e.name==n;});};
    std::set<std::string> intrinsics;
    for(const auto& f:funcs)for(const auto& b:f.blocks)for(const auto& o:b.ops)
        if(o.code=="assume"||o.code=="expect"||o.code=="pow")intrinsics.insert(o.code);
    if(intrinsics.contains("assume")&&!hasExtern("llvm.assume"))out<<"declare void @llvm.assume(i1)\n";
    if(intrinsics.contains("expect")&&!hasExtern("llvm.expect.i1"))out<<"declare i1 @llvm.expect.i1(i1, i1)\n";
    if(intrinsics.contains("pow")&&!hasExtern("llvm.pow.f64"))out<<"declare double @llvm.pow.f64(double, double)\n";
    for(const auto& g:globals){out<<"@"<<g.name<<" = private unnamed_addr constant ["<<g.bytes.size()<<" x i8] c\"";
        for(unsigned char c:g.bytes){if(c>=32&&c<=126&&c!='"'&&c!='\\')out<<c;
        else{out<<"\\"<<std::hex<<std::uppercase<<std::setw(2)<<std::setfill('0')<<(int)c<<std::dec;}}
        out<<"\"\n";}
    for(const auto& f:funcs){out<<"\ndefine "<<llvm_type(f.result)<<" @"<<f.name<<"(";
        for(size_t i=0;i<f.params.size();++i){if(i)out<<", ";out<<llvm_type(f.params[i].second)<<" %"<<f.params[i].first;}
        out<<") {\n";
        for(const auto& b:f.blocks){out<<b.name<<":\n";
            for(const auto& o:b.ops){out<<"  ";if(!o.def.empty())out<<"%"<<o.def<<" = ";
                auto a=[&](size_t i){return o.args.at(i).llvm();};
                if(o.code=="alloca")out<<"alloca "<<llvm_type(type(o.aux));
                else if(o.code=="load")out<<"load "<<llvm_type(o.result)<<", ptr "<<a(0)<<(o.align?", align "+std::to_string(o.align):"");
                else if(o.code=="store")out<<"store "<<llvm_type(o.args[0].ty)<<" "<<a(0)<<", ptr "<<a(1)<<(o.align?", align "+std::to_string(o.align):"");
                else if(o.code=="ptr.add")out<<"getelementptr i8, ptr "<<a(0)<<", i64 "<<a(1);
                else if(o.code=="global.addr"){
                    size_t n=0;for(const auto& g:globals)if(g.name==o.aux){n=g.bytes.size();break;}
                    out<<"getelementptr inbounds ["<<n<<" x i8], ptr @"<<o.aux<<", i64 0, i64 0";
                }
                else if(o.code=="icmp"||o.code=="fcmp")out<<o.code<<" "<<(o.flags.empty()?"":o.flags+" ")<<o.aux<<" "<<llvm_type(o.args[0].ty)<<" "<<a(0)<<", "<<a(1);
                else if(o.code=="phi"){out<<"phi "<<llvm_type(o.result)<<" ";for(size_t j=0;j<o.args.size();++j){if(j)out<<", ";out<<"[ "<<a(j)<<", %"<<o.args[j].incoming<<" ]";}}
                else if(o.code=="select")out<<"select i1 "<<a(0)<<", "<<llvm_type(o.args[1].ty)<<" "<<a(1)<<", "<<llvm_type(o.args[2].ty)<<" "<<a(2);
                else if(o.code=="call"){
                    out<<"call "<<(o.flags.empty()?"":o.flags+" ")<<llvm_type(o.result)<<" @"<<o.aux<<"(";
                    for(size_t j=0;j<o.args.size();++j){if(j)out<<", ";out<<llvm_type(o.args[j].ty)<<" "<<a(j);}out<<")";
                }
                else if(o.code=="br"){
                    if(o.args.size()==1)out<<"br label "<<a(0);
                    else out<<"br i1 "<<a(0)<<", label "<<a(1)<<", label "<<a(2);
                }
                else if(o.code=="ret"){
                    if(o.args.empty())out<<"ret void";
                    else out<<"ret "<<llvm_type(o.args[0].ty)<<" "<<a(0);
                }
                else if(o.code=="unreachable")out<<"unreachable";
                else if(o.code=="insert")out<<"insertvalue %Val "<<a(0)<<", "<<llvm_type(o.args[1].ty)<<" "<<a(1)<<", "<<o.aux;
                else if(o.code=="extract")out<<"extractvalue %Val "<<a(0)<<", "<<o.aux;
                else if(o.code=="bitcast"||o.code=="trunc"||o.code=="zext"||o.code=="sext"||o.code=="sitofp"||o.code=="fptosi"||o.code=="ptrtoint"||o.code=="inttoptr")
                    out<<o.code<<" "<<llvm_type(o.args[0].ty)<<" "<<a(0)<<" to "<<llvm_type(o.result);
                else if(o.code=="assume")out<<"call void @llvm.assume(i1 "<<a(0)<<")";
                else if(o.code=="expect")out<<"call i1 @llvm.expect.i1(i1 "<<a(0)<<", i1 "<<a(1)<<")";
                else if(o.code=="pow")out<<"call "<<(o.flags.empty()?"":o.flags+" ")<<"double @llvm.pow.f64(double "<<a(0)<<", double "<<a(1)<<")";
                else if(o.code=="fneg")out<<"fneg "<<(o.flags.empty()?"":o.flags+" ")<<llvm_type(o.result)<<" "<<a(0);
                else out<<o.code<<" "<<(o.flags.empty()?"":o.flags+" ")<<llvm_type(o.result)<<" "<<a(0)<<", "<<a(1);
                out<<"\n";
            }
        }out<<"}\n";
    }return out.str();
}
inline void Module::verify()const{
    std::map<std::string,std::pair<Type,std::vector<Type>>> symbols;
    std::set<std::string> globalNames;
    for(const auto& g:globals){if(!ident(g.name)||!globalNames.insert(g.name).second||g.bytes.empty()||g.bytes.back()!='\0')throw Error("invalid or duplicate global string: "+g.name);}
    for(const auto& e:externs){if(!ident(e.name)||symbols.contains(e.name))throw Error("duplicate or invalid external symbol: "+e.name);
        for(auto t:e.params)if(t==Type::Void)throw Error("void argument in external");symbols[e.name]={e.result,e.params};}
    for(const auto& f:funcs){if(!ident(f.name)||symbols.contains(f.name))throw Error("duplicate or invalid function: "+f.name);
        std::vector<Type> ts;for(const auto& [n,t]:f.params){if(!ident(n)||t==Type::Void)throw Error("invalid parameter");ts.push_back(t);}
        symbols[f.name]={f.result,ts};}
    for(const auto& f:funcs){if(f.blocks.empty()||f.blocks.front().name!="entry")throw Error("KA-HX function must start with entry block: "+f.name);
        std::map<std::string,size_t> labels;std::map<std::string,std::pair<Type,std::pair<size_t,size_t>>> defs;
        for(const auto& [p,t]:f.params)if(!defs.emplace(p,std::make_pair(t,std::make_pair(f.blocks.size(),0))).second)throw Error("duplicate parameter: "+p);
        for(size_t bi=0;bi<f.blocks.size();++bi){const auto& b=f.blocks[bi];if(!ident(b.name)||!labels.emplace(b.name,bi).second)throw Error("duplicate/invalid block: "+b.name);
            if(b.ops.empty()||!b.ops.back().terminal())throw Error("unterminated block "+f.name+":"+b.name);
            bool nonphi=false;
            for(size_t oi=0;oi<b.ops.size();++oi){const auto& o=b.ops[oi];opid(o.code);
                if(o.terminal()&&oi+1!=b.ops.size())throw Error("instruction after terminator");
                if(o.code=="phi"&&nonphi)throw Error("phi not at start of block");if(o.code!="phi")nonphi=true;
                if(o.def.empty()&&o.code!="call"&&o.code!="store"&&o.code!="assume"&&!o.terminal())throw Error("KA-HX result operation requires SSA destination");
                if(o.align<0||o.align>1048576||(o.align&&(o.align&(o.align-1))))throw Error("invalid memory alignment");
                if(o.def.empty()){if(o.result!=Type::Void)throw Error("value operation without destination");}
                else {if(!ident(o.def)||o.result==Type::Void||!defs.emplace(o.def,std::make_pair(o.result,std::make_pair(bi,oi))).second)throw Error("SSA duplicate or invalid value: "+o.def);}
                for(const auto& v:o.args){if(v.kind=="imm") {if(v.text.empty()||v.text.find_first_of(";\n\r")!=std::string::npos)throw Error("invalid immediate");}
                    else if(v.kind=="reg"||v.kind=="global"||v.kind=="block"){if(!ident(v.text))throw Error("bad operand identifier");}
                    else throw Error("unknown operand kind");}
            }
        }
        std::vector<std::set<size_t>> preds(f.blocks.size());std::vector<std::vector<size_t>> succ(f.blocks.size());
        for(size_t bi=0;bi<f.blocks.size();++bi){const auto& tail=f.blocks[bi].ops.back();
            if(tail.code!="br")continue;
            if(tail.args.size()!=1&&tail.args.size()!=3)throw Error("branch arity invalid");
            if(tail.args.size()==3&&tail.args[0].ty!=Type::I1)throw Error("branch condition must be i1");
            for(size_t j=tail.args.size()==1?0:1;j<tail.args.size();++j){const auto& v=tail.args[j];
                if(v.kind!="block"||!labels.contains(v.text))throw Error("unknown branch target: "+v.text);
                size_t dest=labels.at(v.text);succ[bi].push_back(dest);preds[dest].insert(bi);
            }
        }
        std::set<size_t> reach{0};bool changed=true;while(changed){changed=false;for(size_t bi=0;bi<f.blocks.size();++bi)
            if(reach.contains(bi))for(auto d:succ[bi])changed|=reach.insert(d).second;}
        std::vector<std::set<size_t>> dom(f.blocks.size());for(size_t bi=0;bi<f.blocks.size();++bi)dom[bi]=bi==0?std::set<size_t>{0}:reach.contains(bi)?reach:std::set<size_t>{bi};
        changed=true;while(changed){changed=false;for(size_t bi=1;bi<f.blocks.size();++bi)if(reach.contains(bi)){
            std::set<size_t> intersect;bool first=true;for(auto p:preds[bi])if(reach.contains(p)){
                if(first){intersect=dom[p];first=false;}else{std::set<size_t> next;
                    std::set_intersection(intersect.begin(),intersect.end(),dom[p].begin(),dom[p].end(),std::inserter(next,next.begin()));intersect=std::move(next);}}
            intersect.insert(bi);if(dom[bi]!=intersect){dom[bi]=std::move(intersect);changed=true;}
        }}
        for(size_t bi=0;bi<f.blocks.size();++bi){const auto& b=f.blocks[bi];for(size_t oi=0;oi<b.ops.size();++oi){const auto& o=b.ops[oi];
            const auto failop=[&](std::string s){throw Error("KA-HX "+f.name+":"+b.name+" "+o.code+": "+s);};
            auto need=[&](size_t count){if(o.args.size()!=count)failop("incorrect operand count");};
            auto require=[&](size_t pos,Type t){if(o.args.at(pos).ty!=t)failop("incorrect operand type");};
            if(o.code=="alloca"){need(0);if(o.result!=Type::Ptr||type(o.aux)==Type::Void)failop("alloca requires a nonvoid element and returns ptr");}
            else if(o.code=="load"){need(1);require(0,Type::Ptr);if(o.result==Type::Void)failop("load cannot be void");}
            else if(o.code=="store"){need(2);require(1,Type::Ptr);if(o.args[0].ty==Type::Void)failop("store cannot be void");}
            else if(o.code=="ptr.add"){need(2);require(0,Type::Ptr);require(1,Type::I64);if(o.result!=Type::Ptr)failop("pointer addition must return ptr");}
            else if(o.code=="global.addr"){need(0);if(o.result!=Type::Ptr||!globalNames.contains(o.aux))failop("invalid global address");}
            else if(o.code=="icmp"||o.code=="fcmp"){need(2);if(o.result!=Type::I1||o.args[0].ty!=o.args[1].ty)failop("comparison types");
                if(o.code=="icmp"&&std::set<std::string>{"eq","ne","slt","sle","sgt","sge"}.count(o.aux)==0)failop("comparison predicate");
                if(o.code=="fcmp"&&std::set<std::string>{"oeq","one","une","olt","ole","ogt","oge"}.count(o.aux)==0)failop("float predicate");}
            else if(o.code=="phi"){if(o.args.empty())failop("empty phi");std::set<size_t> sources;
                for(const auto& v:o.args){if(v.ty!=o.result||v.incoming.empty()||!labels.contains(v.incoming))failop("invalid phi input");sources.insert(labels.at(v.incoming));}
                if(sources!=preds[bi]||sources.size()!=o.args.size())failop("phi predecessor mismatch");}
            else if(o.code=="select"){need(3);require(0,Type::I1);if(o.args[1].ty!=o.result||o.args[2].ty!=o.result)failop("select value mismatch");}
            else if(o.code=="call"){if(!symbols.contains(o.aux))failop("undeclared function: "+o.aux);
                const auto& [ret,args]=symbols.at(o.aux);if(ret!=o.result||args.size()!=o.args.size())failop("call signature mismatch");
                for(size_t i=0;i<args.size();++i)require(i,args[i]);}
            else if(o.code=="br"){if(o.args.size()==3)require(0,Type::I1);}
            else if(o.code=="ret"){if(f.result==Type::Void){need(0);}else{need(1);require(0,f.result);}}
            else if(o.code=="unreachable"){need(0);}
            else if(o.code=="insert"){need(2);require(0,Type::Tagged);require(1,Type::I64);if(o.result!=Type::Tagged||(o.aux!="0"&&o.aux!="1"))failop("invalid tagged field insert");}
            else if(o.code=="extract"){need(1);require(0,Type::Tagged);if(o.result!=Type::I64||(o.aux!="0"&&o.aux!="1"))failop("invalid tagged field extract");}
            else if(o.code=="bitcast"||o.code=="zext"||o.code=="sext"||o.code=="trunc"||o.code=="sitofp"||o.code=="fptosi"||o.code=="ptrtoint"||o.code=="inttoptr"){
                need(1);auto src=o.args[0].ty,dst=o.result;
                auto width=[](Type t){return t==Type::I1?1:t==Type::I32?32:t==Type::I64?64:0;};
                bool okay=o.code=="bitcast"?((src==Type::F64&&dst==Type::I64)||(src==Type::I64&&dst==Type::F64)):
                    o.code=="zext"||o.code=="sext"?(width(src)>0&&width(dst)>width(src)):
                    o.code=="trunc"?(width(src)>width(dst)&&width(dst)>0):
                    o.code=="sitofp"?(width(src)>0&&dst==Type::F64):
                    o.code=="fptosi"?(src==Type::F64&&width(dst)>0):
                    o.code=="ptrtoint"?(src==Type::Ptr&&dst==Type::I64):
                    (src==Type::I64&&dst==Type::Ptr);
                if(!okay)failop("invalid cast types");
            }
            else if(o.code=="assume"){need(1);require(0,Type::I1);if(o.result!=Type::Void||!o.def.empty())failop("assume must be void and require i1");}
            else if(o.code=="expect"){need(2);require(0,Type::I1);require(1,Type::I1);if(o.result!=Type::I1)failop("expect must return i1");}
            else if(o.code=="pow"){need(2);require(0,Type::F64);require(1,Type::F64);if(o.result!=Type::F64)failop("pow must return f64");}
            else if(o.code=="fneg"){need(1);require(0,Type::F64);if(o.result!=Type::F64)failop("fneg result");}
            else {need(2);if(o.args[0].ty!=o.result||o.args[1].ty!=o.result)failop("binary operand mismatch");
                if(o.code=="xor"||o.code=="and"){
                    if(o.result!=Type::I1)failop("logical operand must be i1");
                }else if(start(o.code,"f")){
                    if(o.result!=Type::F64)failop("floating arithmetic requires f64");
                }else if(o.result!=Type::I64&&o.result!=Type::I32)failop("integer arithmetic requires i32/i64");
            }
            if(!o.flags.empty()&&o.flags!="nsw"&&o.flags!="fast")failop("unsupported operation flag");
            for(const auto& v:o.args){if(v.kind!="reg")continue;auto it=defs.find(v.text);
                if(it==defs.end())failop("undefined SSA value "+v.text);
                if(it->second.first!=v.ty)failop("SSA operand type mismatch: "+v.text);
                size_t useblock=bi,useinst=oi;
                if(o.code=="phi"){useblock=labels.at(v.incoming);useinst=f.blocks[useblock].ops.size();}
                auto [db,di]=it->second.second;if(db==f.blocks.size())continue;
                if(db==useblock){if(di>=useinst)failop("use before definition");}
                else if(reach.contains(useblock)&&!dom[useblock].contains(db))failop("non-dominating SSA use");
            }
        }}
    }
}

// Native KA-HX passes operate only on typed operands and opcodes. This is not
// the historical LLVM-text CSE/folding adapter.
inline bool fold_integer(const Op& o,Value& folded){
    if(o.def.empty()||(o.code!="add"&&o.code!="sub"&&o.code!="mul")||
       (o.result!=Type::I64&&o.result!=Type::I32)||o.args.size()!=2||
       o.args[0].kind!="imm"||o.args[1].kind!="imm")return false;
    std::int64_t sa=0,sb=0;
    try{
        size_t pa=0,pb=0;sa=std::stoll(o.args[0].text,&pa);sb=std::stoll(o.args[1].text,&pb);
        if(pa!=o.args[0].text.size()||pb!=o.args[1].text.size())return false;
    }catch(...){return false;}
    auto a=std::bit_cast<std::uint64_t>(sa),b=std::bit_cast<std::uint64_t>(sb);
    std::uint64_t result=0;
    if(o.code=="add"){
        result=a+b;if(((~(a^b))&(a^result))>>63)return false;
    }else if(o.code=="sub"){
        result=a-b;if(((a^b)&(a^result))>>63)return false;
    }else{
        const auto absolute=[](std::uint64_t bits){return (bits>>63)?(std::uint64_t(0)-bits):bits;};
        auto x=absolute(a),y=absolute(b);bool negative=((a^b)>>63)!=0;
        const auto limit=negative?(std::uint64_t{1}<<63):static_cast<std::uint64_t>(INT64_MAX);
        if(y&&x>limit/y)return false;
        result=x*y;if(negative)result=std::uint64_t{0}-result;
    }
    const auto signedResult=std::bit_cast<std::int64_t>(result);
    if(o.result==Type::I32&&(signedResult<INT32_MIN||signedResult>INT32_MAX))return false;
    folded=val(o.result,std::to_string(signedResult));return true;
}
inline bool is_pure(std::string_view op){
    static const std::set<std::string> pure={"add","sub","mul","sdiv","srem",
        "fadd","fsub","fmul","fdiv","fneg","xor","and","icmp","fcmp",
        "phi","select","insert","extract","bitcast","zext","sext","trunc",
        "sitofp","fptosi","ptrtoint","inttoptr","ptr.add","global.addr","pow","expect"};
    return pure.contains(std::string(op));
}
inline void optimize(Module& module){
    module.verify();
    for(auto& f:module.funcs){
        std::map<std::string,Value> constants;
        for(int pass=0;pass<8;++pass){
            bool changed=false;
            for(auto& b:f.blocks){
                std::vector<Op> rewritten;
                for(auto& instruction:b.ops){
                    for(auto& arg:instruction.args){
                        if(arg.kind!="reg")continue;
                        auto it=constants.find(arg.text);
                        if(it!=constants.end()){
                            const auto predecessor=arg.incoming;
                            arg=it->second;arg.incoming=predecessor;
                        }
                    }
                    Value folded;
                    if(fold_integer(instruction,folded)){
                        constants[instruction.def]=std::move(folded);
                        changed=true;
                    }else rewritten.push_back(std::move(instruction));
                }
                b.ops=std::move(rewritten);
            }
            if(!changed)break;
        }
        // Reapply constants to instructions seen earlier than their definitions
        // in the physical traversal (SSA dominance is still verified).
        for(auto& b:f.blocks)for(auto& o:b.ops)for(auto& v:o.args){
            if(v.kind!="reg")continue;
            auto it=constants.find(v.text);
            if(it!=constants.end()){auto incoming=v.incoming;v=it->second;v.incoming=incoming;}
        }
        // CSE is local to a basic block, so no cross-branch speculation.
        for(auto& b:f.blocks){
            std::map<std::string,std::string> seen,replaced;
            std::vector<Op> rewritten;
            for(auto& o:b.ops){
                for(auto& v:o.args)if(v.kind=="reg"&&replaced.contains(v.text))v.text=replaced.at(v.text);
                if(!o.def.empty()&&o.code!="phi"&&is_pure(o.code)){
                    std::ostringstream key;key<<o.code<<'|'<<type_name(o.result)<<'|'<<o.aux<<'|'<<o.flags<<'|'<<o.align;
                    for(const auto& v:o.args)key<<'|'<<type_name(v.ty)<<':'<<v.kind<<':'<<v.text;
                    if(auto it=seen.find(key.str());it!=seen.end()){replaced[o.def]=it->second;continue;}
                    seen[key.str()]=o.def;
                }
                rewritten.push_back(std::move(o));
            }
            b.ops=std::move(rewritten);
            // Dominated uses in other blocks are eligible because duplicate
            // instructions were defined in the same block as their replacement.
            for(auto& target:f.blocks)for(auto& o:target.ops)for(auto& v:o.args)
                if(v.kind=="reg"&&replaced.contains(v.text))v.text=replaced.at(v.text);
        }
        bool changed=true;
        while(changed){
            changed=false;
            std::set<std::string> used;
            for(const auto& b:f.blocks)for(const auto& o:b.ops)for(const auto& v:o.args)
                if(v.kind=="reg")used.insert(v.text);
            for(auto& b:f.blocks){
                auto old=b.ops.size();
                b.ops.erase(std::remove_if(b.ops.begin(),b.ops.end(),[&](const Op& o){
                    return !o.def.empty()&&is_pure(o.code)&&!used.contains(o.def);
                }),b.ops.end());
                changed|=b.ops.size()!=old;
            }
        }
    }
    module.verify();
}
} // namespace kya::neutral
