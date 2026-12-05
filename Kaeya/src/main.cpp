// Kaeya native compiler — C++26-first bootstrap.
// MIT-style educational reference implementation; see README for exact feature support.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "ka_neutral.hpp"
#include "ka_process.hpp"
#include "ka_target.hpp"

namespace fs = std::filesystem;
namespace kya {
struct Error : std::runtime_error { using runtime_error::runtime_error; };
[[noreturn]] void fail(int line, std::string msg) { throw Error("line " + std::to_string(line) + ": " + msg); }

enum class TK { Word, Number, String, Sym, Newline, Indent, Dedent, End };
struct Token { TK type; std::string s; int line=1, col=1; };
std::vector<Token> lex(const std::string& source) {
    std::vector<Token> out;
    std::vector<int> indents{0};
    bool blockComment=false;
    int lineNo=0;
    std::istringstream input(source);
    std::string raw;
    while (std::getline(input,raw)) {
        ++lineNo;
        if (!raw.empty() && raw.back()=='\r') raw.pop_back();
        std::string code;
        bool inString=false, escape=false;
        for (size_t i=0;i<raw.size();++i) {
            char c=raw[i];
            if (blockComment) {
                if (c=='#' && i+1<raw.size() && raw[i+1]=='#') {blockComment=false; ++i;}
                else if (c!='\t') code+=' ';
                continue;
            }
            if (inString) {
                code+=c;
                if (escape) escape=false;
                else if (c=='\\') escape=true;
                else if (c=='"') inString=false;
                continue;
            }
            if (c=='"') {inString=true; code+=c; continue;}
            if (c=='#' && i+1<raw.size() && raw[i+1]=='#') {blockComment=true; ++i; continue;}
            if (c=='#') break;
            code+=c;
        }
        if (inString) fail(lineNo,"unterminated string");
        size_t p=0;
        while (p<code.size() && (code[p]==' '||code[p]=='\t')) {
            if (code[p]=='\t') fail(lineNo,"tabs are not legal indentation; use spaces");
            ++p;
        }
        if (p==code.size()) continue;
        int indent=static_cast<int>(p);
        if (indent>indents.back()) {indents.push_back(indent); out.push_back({TK::Indent,"<INDENT>",lineNo,1});}
        else if (indent<indents.back()) {
            while (indents.size()>1 && indent<indents.back()) {indents.pop_back();out.push_back({TK::Dedent,"<DEDENT>",lineNo,1});}
            if (indent!=indents.back()) fail(lineNo,"inconsistent indentation");
        }
        while (p<code.size()) {
            unsigned char c=static_cast<unsigned char>(code[p]);
            if (c==' '||c=='\t') {++p;continue;}
            int col=static_cast<int>(p+1);
            if ((c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_') {
                auto start=p++;
                while(p<code.size()) {
                    unsigned char t=static_cast<unsigned char>(code[p]);
                    if ((t>='a'&&t<='z')||(t>='A'&&t<='Z')||(t>='0'&&t<='9')||t=='_') ++p;
                    else break;
                }
                out.push_back({TK::Word,code.substr(start,p-start),lineNo,col});
                continue;
            }
            if (std::isdigit(c)) {
                auto start=p++;
                while(p<code.size() && std::isdigit(static_cast<unsigned char>(code[p]))) ++p;
                if (p+1<code.size() && code[p]=='.' && std::isdigit(static_cast<unsigned char>(code[p+1]))) {
                    ++p;
                    while(p<code.size() && std::isdigit(static_cast<unsigned char>(code[p]))) ++p;
                }
                out.push_back({TK::Number,code.substr(start,p-start),lineNo,col});
                continue;
            }
            if (c=='"') {
                ++p; std::string s; bool closed=false;
                while (p<code.size()) {
                    char z=code[p++];
                    if (z=='"') {closed=true;break;}
                    if (z=='\\') {
                        if(p>=code.size()) fail(lineNo,"invalid string escape");
                        char n=code[p++];
                        if(n=='n') s+='\n'; else if(n=='t') s+='\t'; else if(n=='r') s+='\r';
                        else if(n=='0') s+='\0'; else if(n=='"') s+='"'; else if(n=='\\') s+='\\';
                        else fail(lineNo,"unknown string escape");
                    } else s+=z;
                }
                if(!closed) fail(lineNo,"unterminated string");
                out.push_back({TK::String,s,lineNo,col});continue;
            }
            if(p+1<code.size()) {
                auto s=code.substr(p,2);
                if(s=="->"||s=="=="||s=="!="||s=="<="||s==">="||s=="**"||s=="//"||s=="..") {
                    out.push_back({TK::Sym,s,lineNo,col});p+=2;continue;
                }
            }
            if(std::string_view("+-*/%=<>():,").find(static_cast<char>(c))!=std::string_view::npos) {
                out.push_back({TK::Sym,std::string(1,static_cast<char>(c)),lineNo,col});++p;continue;
            }
            fail(lineNo,"unexpected character '"+std::string(1,static_cast<char>(c))+"'");
        }
        out.push_back({TK::Newline,"<NL>",lineNo,static_cast<int>(code.size()+1)});
    }
    if(blockComment) fail(lineNo,"unterminated ## multiline comment");
    while(indents.size()>1) {indents.pop_back();out.push_back({TK::Dedent,"<DEDENT>",lineNo+1,1});}
    out.push_back({TK::End,"<EOF>",lineNo+1,1});
    return out;
}

enum class K: unsigned char {
    Num=0x01, Text=0x02, Truth=0x03, Nil=0x04, Name=0x05,
    Binary=0x20, Unary=0x21, Call=0x22,
    Let=0x30, Alias=0x31, Assign=0x32, Eval=0x33,
    Return=0x34, If=0x35, While=0x36, For=0x37,
    Break=0x38, Continue=0x39, Pass=0x3A,
    Func=0x40, Extern=0x41
};
struct Node {
    K k; std::string s, typeName; int line=1;
    std::vector<std::unique_ptr<Node>> args, body, otherwise;
    std::vector<std::pair<std::string,std::string>> params;
    Node(K kind,std::string value={},int ln=1):k(kind),s(std::move(value)),line(ln){}
};
using NP=std::unique_ptr<Node>;
NP make(K k,std::string s={},int line=1){return std::make_unique<Node>(k,std::move(s),line);}
struct Parser {
    const std::vector<Token>& t; size_t at=0;
    const Token& cur() const {return t.at(at);}
    bool is(std::string_view s) const {return cur().s==s;}
    bool eat(std::string_view s) {if(is(s)){++at;return true;}return false;}
    void expect(std::string_view s){if(!eat(s))fail(cur().line,"expected '"+std::string(s)+"', found '"+cur().s+"'");}
    Token word(){auto v=cur(); if(v.type!=TK::Word)fail(v.line,"identifier expected");++at;return v;}
    void nl(){if(cur().type!=TK::Newline)fail(cur().line,"end of statement required (semicolon-free syntax)");++at;}
    NP expr(int minPrec=0) {
        NP left;
        auto start=cur();
        if(eat("-")||eat("not")||eat("+")) {
            auto n=make(K::Unary,start.s,start.line);n->args.push_back(expr(8));left=std::move(n);
        } else if(eat("(")) {left=expr();expect(")");}
        else if(cur().type==TK::Number) {left=make(K::Num,cur().s,cur().line);++at;}
        else if(cur().type==TK::String) {left=make(K::Text,cur().s,cur().line);++at;}
        else if(is("true")||is("false")) {left=make(K::Truth,cur().s,cur().line);++at;}
        else if(eat("null")) left=make(K::Nil,"null",start.line);
        else if(cur().type==TK::Word) {left=make(K::Name,cur().s,cur().line);++at;}
        else fail(cur().line,"expected expression, got '"+cur().s+"'");
        while(true) {
            if(is("(") && left->k==K::Name) {
                auto n=make(K::Call,left->s,left->line);++at;
                if(!eat(")")) {do {n->args.push_back(expr());}while(eat(","));expect(")");}
                left=std::move(n);continue;
            }
            auto op=cur().s;
            int prec = (op=="or")?1:(op=="and")?2:(op=="=="||op=="!=")?3:
                (op=="<"||op==">"||op=="<="||op==">=")?4:(op=="..")?5:
                (op=="+"||op=="-")?6:(op=="*"||op=="/"||op=="//"||op=="%")?7:(op=="**")?9:-1;
            if(prec<minPrec)break;
            ++at;
            auto n=make(K::Binary,op,cur().line);
            n->args.push_back(std::move(left));
            n->args.push_back(expr(prec+(op=="**"?0:1)));
            left=std::move(n);
        }
        return left;
    }
    std::vector<NP> block(){
        nl();
        if(cur().type!=TK::Indent)fail(cur().line,"indented block required");
        ++at;std::vector<NP> result;
        while(cur().type!=TK::Dedent && cur().type!=TK::End) result.push_back(stmt());
        if(cur().type!=TK::Dedent)fail(cur().line,"missing dedent");
        ++at;return result;
    }
    NP stmt(){
        auto tok=cur();
        if(eat("fn")||eat("routine")||eat("extern")) {
            bool ext=tok.s=="extern";
            if(ext)expect("fn");
            auto name=word();auto n=make(ext?K::Extern:K::Func,name.s,tok.line);
            expect("(");
            if(!eat(")")) {
                do {
                    auto p=word();std::string ty="any";
                    if(eat(":"))ty=word().s;
                    n->params.push_back({p.s,ty});
                } while(eat(","));
                expect(")");
            }
            if(eat("->"))n->typeName=word().s;
            else n->typeName=ext?"i32":"auto";
            if(ext){nl();return n;}
            expect(":");n->body=block();return n;
        }
        if(eat("let")||eat("counter")||eat("alias")) {
            bool al=tok.s=="alias";auto name=word();auto n=make(al?K::Alias:K::Let,name.s,tok.line);
            if(tok.s=="counter")n->typeName="int";
            if(eat(":"))n->typeName=word().s;
            expect("="); n->args.push_back(expr());nl();return n;
        }
        if(eat("return")) {
            auto n=make(K::Return,"",tok.line);
            if(cur().type!=TK::Newline)n->args.push_back(expr());
            nl();return n;
        }
        if(eat("if")) {
            auto n=make(K::If,"",tok.line);n->args.push_back(expr());expect(":");n->body=block();
            if(eat("else")) {expect(":");n->otherwise=block();}
            else if(eat("elif")) {
                auto nested=make(K::If,"",cur().line);nested->args.push_back(expr());expect(":");nested->body=block();
                if(eat("else")){expect(":");nested->otherwise=block();}
                n->otherwise.push_back(std::move(nested));
            }
            return n;
        }
        if(eat("while")) {
            auto n=make(K::While,"",tok.line);n->args.push_back(expr());expect(":");n->body=block();return n;
        }
        if(eat("for")) {
            auto name=word();auto n=make(K::For,name.s,tok.line);
            expect("in");n->args.push_back(expr());expect(":");n->body=block();return n;
        }
        if(eat("break")){nl();return make(K::Break,"",tok.line);}
        if(eat("continue")){nl();return make(K::Continue,"",tok.line);}
        if(eat("pass")){nl();return make(K::Pass,"",tok.line);}
        if(cur().type==TK::Word && at+1<t.size() && t[at+1].s=="=") {
            auto n=make(K::Assign,cur().s,cur().line);at+=2;n->args.push_back(expr());nl();return n;
        }
        auto n=make(K::Eval,"",tok.line);n->args.push_back(expr());nl();return n;
    }
    std::vector<NP> parse(){std::vector<NP> p;while(cur().type!=TK::End) p.push_back(stmt());return p;}
};

NP lower(const Node& n) {
    auto x=make(n.k,n.s,n.line);x->typeName=n.typeName;x->params=n.params;
    for(auto& a:n.args)x->args.push_back(lower(*a));
    for(auto& b:n.body)x->body.push_back(lower(*b));
    for(auto& b:n.otherwise)x->otherwise.push_back(lower(*b));
    // Literal-only constant exponent folding, like-pair cancellation, identity reduction.
    if(x->k==K::Binary && x->args.size()==2 && x->args[0]->k==K::Num && x->args[1]->k==K::Num) {
        const auto& a=x->args[0]->s; const auto& b=x->args[1]->s;
        if(a.find('.')==std::string::npos && b.find('.')==std::string::npos) {
            try {
                auto l=std::stoll(a),r=std::stoll(b);
                if(x->s=="+" && r==0) return make(K::Num,a,n.line);
                if(x->s=="-" && l==r) return make(K::Num,"0",n.line);
                if(x->s=="*" && r==1) return make(K::Num,a,n.line);
                if(x->s=="**" && r==0) return make(K::Num,"1",n.line);
                if(x->s=="**" && r==1) return make(K::Num,a,n.line);
            }catch(const std::exception&){}
        }
    }
    return x;
}
std::vector<NP> lower_program(const std::vector<NP>& p) {std::vector<NP> q;for(auto& n:p)q.push_back(lower(*n));return q;}
std::string label(const Node& n){
    auto k=static_cast<int>(n.k);std::ostringstream os;os<<"0x"<<std::hex<<std::setw(2)<<std::setfill('0')<<k<<" "<<n.s;
    if(!n.typeName.empty())os<<" :"<<n.typeName;
    return os.str();
}
std::string safe_dot(std::string s){std::string v;for(char c:s){if(c=='"'||c=='\\')v+='\\';if(c=='\n')v+="\\n";else v+=c;}return v;}
void dot_node(std::ostream& out,const Node& n,size_t& seq,size_t parent=0) {
    auto id=++seq;out<<"  n"<<id<<" [label=\""<<safe_dot(label(n))<<"\"]\n";
    if(parent)out<<"  n"<<parent<<" -> n"<<id<<"\n";
    for(auto& a:n.args)dot_node(out,*a,seq,id);
    for(auto& b:n.body)dot_node(out,*b,seq,id);
    for(auto& b:n.otherwise)dot_node(out,*b,seq,id);
}
void graph(const std::vector<NP>& p,const fs::path& file){std::ofstream out(file);if(!out)throw Error("cannot write AST graph");out<<"digraph KA_Lattice {\n  graph [rankdir=LR]; node [shape=box];\n  root [label=\"PROGRAM | lattice graph\"];\n";size_t i=0;for(auto& n:p){auto before=i;dot_node(out,*n,i);out<<"  root -> n"<<before+1<<"\n";}out<<"}\n";}
enum class Ty {Unknown,Int,I32,Float,Bool,Str,Ptr,Nil,Any,Void};
std::string tyname(Ty t){switch(t){case Ty::Unknown:return "unknown";case Ty::Int:return "int";case Ty::I32:return "i32";case Ty::Float:return "float";case Ty::Bool:return "bool";case Ty::Str:return "str";case Ty::Ptr:return "ptr";case Ty::Nil:return "null";case Ty::Void:return "void";default:return "any";}}
Ty parse_ty(const std::string& s,int line) {
    if(s.empty()||s=="any")return Ty::Any;
    if(s=="auto")return Ty::Unknown;
    if(s=="int")return Ty::Int;
    if(s=="i32")return Ty::I32;
    if(s=="float")return Ty::Float;
    if(s=="bool")return Ty::Bool;
    if(s=="str")return Ty::Str;
    if(s=="ptr")return Ty::Ptr;
    if(s=="void")return Ty::Void;
    fail(line,"unknown type '"+s+"'");
}
Ty join(Ty a,Ty b) {
    if(a==Ty::Unknown)return b;
    if(b==Ty::Unknown)return a;
    if(a==b)return a;
    if((a==Ty::Int&&b==Ty::I32)||(a==Ty::I32&&b==Ty::Int))return Ty::Int;
    return Ty::Any;
}
struct Signature{std::vector<Ty> args;Ty ret=Ty::Any;bool external=false;};
using Signatures=std::map<std::string,Signature>;
struct Vars {std::map<std::string,Ty> ty;std::map<std::string,std::string> aliases;std::map<std::string,Ty> fixed;};
std::string resolve(const Vars& v,std::string name){
    std::set<std::string> seen;
    while(v.aliases.contains(name)){
        if(!seen.insert(name).second)throw Error("alias cycle at '"+name+"'");
        name=v.aliases.at(name);
    }
    return name;
}
Ty infer(const Node& n,const Vars& vars,const Signatures& sig){
    switch(n.k){
    case K::Num:return n.s.find('.')==std::string::npos?Ty::Int:Ty::Float;
    case K::Text:return Ty::Str;
    case K::Truth:return Ty::Bool;
    case K::Nil:return Ty::Nil;
    case K::Name:{auto name=resolve(vars,n.s);auto it=vars.ty.find(name);if(it==vars.ty.end())fail(n.line,"unknown variable '"+n.s+"'");return it->second;}
    case K::Unary:{auto t=infer(*n.args[0],vars,sig);return n.s=="not"?Ty::Bool:t;}
    case K::Binary:{
        auto a=infer(*n.args[0],vars,sig),b=infer(*n.args[1],vars,sig);
        if(n.s=="..")return Ty::Any;
        if(n.s=="=="||n.s=="!="||n.s=="<"||n.s==">"||n.s=="<="||n.s==">="||n.s=="and"||n.s=="or")return Ty::Bool;
        if(a==Ty::Unknown||b==Ty::Unknown)return Ty::Unknown;
        if(n.s=="/")return (a==Ty::Any||b==Ty::Any)?Ty::Any:Ty::Float;
        if(a==Ty::Any||b==Ty::Any)return Ty::Any;
        if((a==Ty::Int||a==Ty::I32)&&(b==Ty::Int||b==Ty::I32))return Ty::Int;
        if((a==Ty::Float||a==Ty::Int||a==Ty::I32)&&(b==Ty::Float||b==Ty::Int||b==Ty::I32))return Ty::Float;
        return Ty::Any;
    }
    case K::Call:{if(n.s=="print"||n.s=="write"||n.s=="swap"||n.s=="free"||n.s=="arena_reset"||n.s=="arena_drop"||n.s=="store_i64"||n.s=="assume"||n.s=="unreachable")return Ty::Void;
        if(n.s=="clock_ns"||n.s=="load_i64"||n.s=="vacuum"||n.s=="gc_objects"||n.s=="gc_bytes"||n.s=="arena_used"||n.s=="guard_hits"||n.s=="guard_misses")return Ty::Int;
        if(n.s=="alloc"||n.s=="offset"||n.s=="arena_new"||n.s=="arena_alloc")return Ty::Ptr;
        if(n.s=="expect")return Ty::Bool;
        auto it=sig.find(n.s);if(it==sig.end())fail(n.line,"unknown function '"+n.s+"'");return it->second.ret;}
    default:return Ty::Void;
    }
}
void collect(const std::vector<NP>& body,Vars& v,const Signatures& sig){
    for(auto& pn:body){const Node& n=*pn;
        if(n.k==K::Let||n.k==K::For){
            if(v.ty.contains(n.s)||v.aliases.contains(n.s))fail(n.line,"duplicate variable '"+n.s+"'");
            Ty declared=n.k==K::For?Ty::Int:(n.typeName.empty()?Ty::Unknown:parse_ty(n.typeName,n.line));
            v.ty[n.s]=declared;if(!n.typeName.empty()||n.k==K::For)v.fixed[n.s]=declared;
        }else if(n.k==K::Alias){
            if(v.ty.contains(n.s)||v.aliases.contains(n.s))fail(n.line,"duplicate alias '"+n.s+"'");
            if(n.args[0]->k!=K::Name)fail(n.line,"alias requires a variable name");
            v.aliases[n.s]=n.args[0]->s;
        }
        if(n.k==K::If||n.k==K::While||n.k==K::For){collect(n.body,v,sig);collect(n.otherwise,v,sig);}
        if(n.k==K::Func||n.k==K::Extern)fail(n.line,"nested functions are not yet supported");
    }
}
Ty infer_returns(const std::vector<NP>& body,const Vars& v,const Signatures& sig) {
    Ty acc=Ty::Unknown;
    for(auto& node:body){const auto& n=*node;
        if(n.k==K::Return){
            Ty t=n.args.empty()?Ty::Void:infer(*n.args[0],v,sig);
            acc=join(acc,t);
        }else if(n.k==K::If||n.k==K::While||n.k==K::For){
            acc=join(acc,infer_returns(n.body,v,sig));
            acc=join(acc,infer_returns(n.otherwise,v,sig));
        }
    }
    return acc;
}
void analyze_stmt(const std::vector<NP>& body,Vars& v,const Signatures& sig){
    for(auto& pn:body){const auto& n=*pn;
        if(n.k==K::Let||n.k==K::Assign){
            auto name=resolve(v,n.s);auto it=v.ty.find(name);if(it==v.ty.end())fail(n.line,"assignment to undeclared variable '"+n.s+"'");
            auto t=infer(*n.args[0],v,sig);
            if(v.fixed.contains(name)) {
                auto fixed=v.fixed.at(name);
                if(t!=Ty::Unknown&&t!=Ty::Any&&t!=fixed&&!(fixed==Ty::Int&&t==Ty::I32)&&!(fixed==Ty::I32&&t==Ty::Int)&&!(fixed==Ty::Float&&(t==Ty::Int||t==Ty::I32)))
                    fail(n.line,"cannot assign "+tyname(t)+" to fixed "+tyname(fixed)+" variable '"+name+"'");
            } else it->second=join(it->second,t);
        }else if(n.k==K::For){
            if(n.args[0]->k!=K::Call&&!(n.args[0]->k==K::Binary&&n.args[0]->s==".."))fail(n.line,"for expects range(start,end[,step]) or start..end");
            if(n.args[0]->k==K::Call && n.args[0]->s!="range")fail(n.line,"for expects range(...)");
            analyze_stmt(n.body,v,sig);
        }else if(n.k==K::If||n.k==K::While){analyze_stmt(n.body,v,sig);analyze_stmt(n.otherwise,v,sig);}
    }
}
Vars variables(const std::vector<NP>& body,const std::vector<std::pair<std::string,std::string>>& params,const Signatures& sig) {
    Vars v;
    for(auto& [name,ty]:params){if(v.ty.contains(name))throw Error("duplicate parameter '"+name+"'");v.ty[name]=parse_ty(ty,1);v.fixed[name]=v.ty[name];}
    collect(body,v,sig);
    for(auto& [name,target]:v.aliases){if(!v.ty.contains(resolve(v,target)))throw Error("alias '"+name+"' targets undeclared variable '"+target+"'");}
    for(int i=0;i<12;++i){auto was=v.ty;analyze_stmt(body,v,sig);if(v.ty==was)break;}
    for(auto& [name,t]:v.ty)if(t==Ty::Unknown)t=Ty::Any;
    return v;
}
// Bounded ahead-of-time call-site specialization. A generic implementation is
// always retained, so dynamic/unknown calls retain their original behavior.
struct GuardVariant {std::string name;std::vector<Ty> args;};
struct Specializer {
    std::vector<NP>& program; Signatures& signatures;
    std::map<std::string,const Node*> origins;
    std::map<std::string,std::string> cache;
    std::map<std::string,int> perFunction;
    int emitted=0;
    std::map<std::string,std::vector<GuardVariant>> guarded;
    explicit Specializer(std::vector<NP>& p,Signatures& s):program(p),signatures(s){
        for(const auto& n:p)if(n->k==K::Func)origins[n->s]=n.get();
    }
    static bool concrete(Ty t){return t==Ty::Int||t==Ty::I32||t==Ty::Float||t==Ty::Bool||t==Ty::Str||t==Ty::Ptr;}
    static std::string code(Ty t){switch(t){case Ty::Int:return "i64";case Ty::I32:return "i32";case Ty::Float:return "f64";case Ty::Bool:return "i1";case Ty::Str:return "str";case Ty::Ptr:return "ptr";default:return "any";}}
    static std::string annotation(Ty t){return t==Ty::Int?"int":t==Ty::I32?"i32":t==Ty::Float?"float":t==Ty::Bool?"bool":t==Ty::Str?"str":t==Ty::Ptr?"ptr":"any";}
    void visit(Node& n,const Vars& vars){
        for(auto& a:n.args)visit(*a,vars);
        if(n.k==K::Call&&origins.contains(n.s)){
            const std::string original=n.s;
            auto old=signatures.at(original);
            if(n.args.size()!=old.args.size())fail(n.line,"incorrect number of arguments for "+original);
            std::vector<Ty> specialized=old.args;
            bool change=false;
            for(size_t j=0;j<n.args.size();++j)if(old.args[j]==Ty::Any){
                auto observed=infer(*n.args[j],vars,signatures);
                if(concrete(observed)){specialized[j]=observed;change=true;}
            }
            if(change){
                std::string key=original,name=original+"__kyspec";
                for(auto t:specialized){key+="/"+code(t);name+="_"+code(t);}
                if(cache.contains(key)){n.s=cache.at(key);}
                else if(emitted<48&&perFunction[original]<8&&!signatures.contains(name)){
                    const Node& origin=*origins.at(original);
                    auto copy=lower(origin);copy->s=name;
                    for(size_t j=0;j<copy->params.size();++j)copy->params[j].second=annotation(specialized[j]);
                    Signature sig=old;sig.args=specialized;sig.ret=Ty::Unknown;
                    signatures[name]=sig;
                    cache[key]=name;n.s=name;
                    program.push_back(std::move(copy));++emitted;++perFunction[original];
                }
            }
        }
        for(auto& child:n.body)visit(*child,vars);
        for(auto& child:n.otherwise)visit(*child,vars);
    }
    void run(){
        // Only scan bodies already present at the start of each pass.
        for(int pass=0;pass<12;++pass){
            const auto count=program.size();const int before=emitted;
            for(size_t i=0;i<count;++i){Node& n=*program[i];
                if(n.k==K::Extern)continue;
                Vars vars;
                if(n.k==K::Func)vars=variables(n.body,n.params,signatures);
                else if(n.k!=K::Func){continue;}
                for(auto& s:n.body)visit(*s,vars);
            }
            // Top-level statements share a single scope, including forward locals.
            std::vector<NP> top;
            for(size_t i=0;i<count;++i)if(program[i]->k!=K::Func&&program[i]->k!=K::Extern)top.push_back(lower(*program[i]));
            if(!top.empty()){
                Vars tv=variables(top,{},signatures);
                for(size_t i=0;i<count;++i)if(program[i]->k!=K::Func&&program[i]->k!=K::Extern)visit(*program[i],tv);
            }
            // Resolve specialized return types for subsequent calls/passes.
            for(int j=0;j<12;++j){bool changed=false;
                for(auto& f:program)if(f->k==K::Func&&f->typeName=="auto"){
                    Vars v=variables(f->body,f->params,signatures);
                    Ty t=infer_returns(f->body,v,signatures);
                    if(t!=Ty::Unknown&&t!=signatures.at(f->s).ret){signatures[f->s].ret=t;changed=true;}
                }
                if(!changed)break;
            }
            if(before==emitted)break;
        }
        for(auto& [name,s]:signatures)if(s.ret==Ty::Unknown)s.ret=Ty::Any;
    }
    // Runtime speculation: only clone exactly tagged integer/float inputs.
    // Mixed tags, boolean, nil, pointers, etc always retain generic semantics.
    // Clones are bounded and compiled ahead of time; no executable JIT pages.
    void prepareGuards(){
        for(const auto& [original,origin]:origins){
            const auto old=signatures.at(original);
            if(std::none_of(old.args.begin(),old.args.end(),[](Ty t){return t==Ty::Any;}))continue;
            const auto canCompile=[&](const Node& node,const auto& self,Ty t)->bool{
                if(node.k==K::Binary&&(node.s=="//"||node.s=="%")&&t==Ty::Float)return false;
                // Integer comparison in the baseline tagged runtime converts
                // to double, which need not preserve i64 equality at >2^53.
                if(node.k==K::Binary&&(node.s=="=="||node.s=="!="||node.s=="<"||node.s==">"||node.s=="<="||node.s==">=")&&t==Ty::Int)return false;
                for(const auto& a:node.args)if(!self(*a,self,t))return false;
                for(const auto& a:node.body)if(!self(*a,self,t))return false;
                for(const auto& a:node.otherwise)if(!self(*a,self,t))return false;
                return true;
            };
            for(Ty candidate:{Ty::Int,Ty::Float}){
                bool allowed=true;
                for(const auto& n:origin->body)if(!canCompile(*n,canCompile,candidate)){allowed=false;break;}
                if(!allowed)continue;
                std::vector<Ty> args=old.args;
                for(auto& t:args)if(t==Ty::Any)t=candidate;
                std::string name=original+"__kyguard_"+code(candidate);
                if(signatures.contains(name))continue;
                auto copy=lower(*origin);copy->s=name;
                for(size_t j=0;j<copy->params.size();++j)copy->params[j].second=annotation(args[j]);
                Signature signature=old;signature.args=args;
                if(origin->typeName=="auto")signature.ret=Ty::Unknown;
                signatures[name]=signature;
                try{(void)variables(copy->body,copy->params,signatures);
                    if(origin->typeName=="auto"){
                        Vars v=variables(copy->body,copy->params,signatures);
                        signature.ret=infer_returns(copy->body,v,signatures);
                        if(signature.ret==Ty::Unknown)signature.ret=Ty::Any;
                        signatures[name]=signature;
                    }
                }catch(const std::exception&){signatures.erase(name);continue;}
                program.push_back(std::move(copy));
                guarded[original].push_back({name,args});
            }
        }
    }
};

struct V {Ty ty;std::string v;};
struct Emitter {
    std::vector<std::pair<std::string,std::string>> strings;
    const Signatures& sig;
    const std::map<std::string,std::vector<GuardVariant>>& guarded;
    std::map<std::string, const Node*> functions;
    int next=0,blocks=0; bool dead=false;
    std::string labelNow="entry";
    Vars vars;
    std::map<std::string,std::string> slots;
    std::vector<std::pair<std::string,std::string>> loops;
    Ty result=Ty::Void;
    std::string scopeId;
    bool hasRootScope=false;
    bool aggressiveFP=false;
    bool hxOptimize=true;
    bool guardedVariant=false;
    neutral::Module neutralModule;
    neutral::Function activeNeutral;
    explicit Emitter(const Signatures& s,const std::map<std::string,std::vector<GuardVariant>>& g,bool fast=false,bool optimize=true):sig(s),guarded(g),aggressiveFP(fast),hxOptimize(optimize){}
    std::string tmp(){return "%v"+std::to_string(++next);}
    // GC-visible SSA temporaries use stable entry-block stack addresses.
    // Root entries are unwound after each statement; repeated loop execution
    // does not grow the root registry unboundedly.
    V protect(V value){
        if(!hasRootScope||(value.ty!=Ty::Str&&value.ty!=Ty::Any))return value;
        auto slot="%gc.tmp."+std::to_string(++next);
        stack(slot,value.ty);
        save(value,slot);
        invoke("",Ty::Void,"kya_root_register",{{Ty::Ptr,slot},{Ty::I32,value.ty==Ty::Str?"2":"1"}});
        return value;
    }
    bool mayProtect(const Node& n)const{
        if(n.k==K::Call){auto it=sig.find(n.s);
            if(it!=sig.end()&&(it->second.ret==Ty::Str||it->second.ret==Ty::Any))return true;
        }
        if(n.k==K::Binary&&n.s!=".."){
            auto ty=infer(n,vars,sig);
            if(ty==Ty::Any||ty==Ty::Str)return true;
        }
        for(const auto& a:n.args)if(mayProtect(*a))return true;
        return false;
    }
    std::string beginTemps(const Node& n){
        if(!mayProtect(n))return "";
        auto scope=tmp();invoke(scope,Ty::Int,"kya_root_scope",{});return scope;
    }
    void endTemps(const std::string& scope){if(!scope.empty())invoke("",Ty::Void,"kya_root_end",{{Ty::Int,scope}});}

    std::string blk(std::string name){return name+std::to_string(++blocks);}
    // Direct AST -> KA-HX lowering. No LLVM textual grammar, parser or legacy
    // instruction adapter participates in constructing the neutral module.
    static neutral::Type nt(Ty t){
        switch(t){case Ty::Int:return neutral::Type::I64;
        case Ty::I32:return neutral::Type::I32;
        case Ty::Float:return neutral::Type::F64;
        case Ty::Bool:return neutral::Type::I1;
        case Ty::Ptr:case Ty::Str:return neutral::Type::Ptr;
        case Ty::Void:return neutral::Type::Void;
        default:return neutral::Type::Tagged;}
    }
    static neutral::Value val(V v){return neutral::val(nt(v.ty),v.v);}
    void emit(neutral::Op operation){
        if(dead)throw Error("backend: emitted operation in terminated block");
        if(activeNeutral.blocks.empty())throw Error("KA-HX block missing");
        if(operation.code=="alloca"&&activeNeutral.blocks.back().name!="entry")
            activeNeutral.blocks.front().ops.insert(activeNeutral.blocks.front().ops.begin(),std::move(operation));
        else activeNeutral.blocks.back().ops.push_back(std::move(operation));
    }
    static std::string bare(std::string id){
        if(!id.empty()&&id[0]=='%')id.erase(0,1);
        return id;
    }
    void stack(std::string id,Ty t){emit({"alloca",bare(id),neutral::Type::Ptr,neutral::type_name(nt(t)),{},0,{}});}
    void save(V v,std::string addr,int align=0){emit({"store",{},neutral::Type::Void,{}, {},align,{val(v),val({Ty::Ptr,addr})}});}
    void readSlot(std::string id,Ty t,std::string addr,int align=0){emit({"load",bare(id),nt(t),{}, {},align,{val({Ty::Ptr,addr})}});}
    void invoke(std::string id,Ty t,std::string symbol,std::vector<V> args,std::string flags={}){
        std::vector<neutral::Value> operands;
        for(const auto& a:args)operands.push_back(val(a));
        emit({"call",bare(id),nt(t),std::move(symbol),std::move(flags),0,std::move(operands)});
    }
    void mathOp(std::string id,std::string op,Ty t,V a,V b,std::string flags={}){
        emit({std::move(op),bare(id),nt(t),{},std::move(flags),0,{val(a),val(b)}});
    }
    void emitCompare(std::string id,std::string pred,V a,V b,bool floating=false,std::string flags={}){
        emit({floating?"fcmp":"icmp",bare(id),neutral::Type::I1,std::move(pred),std::move(flags),0,{val(a),val(b)}});
    }
    void convert(std::string id,std::string opcode,Ty result,V from){
        emit({std::move(opcode),bare(id),nt(result),{}, {},0,{val(from)}});
    }
    void insert(std::string id,V aggregate,V bits,unsigned field){
        emit({"insert",bare(id),neutral::Type::Tagged,std::to_string(field),{},0,{val(aggregate),val(bits)}});
    }
    void extract(std::string id,V aggregate,unsigned field){
        emit({"extract",bare(id),neutral::Type::I64,std::to_string(field),{},0,{val(aggregate)}});
    }
    void address(std::string id,std::string global){
        emit({"global.addr",bare(id),neutral::Type::Ptr,bare(global[0]=='@'?global.substr(1):global),{},0,{}});
    }
    void ptradd(std::string id,V p,V bytes){
        emit({"ptr.add",bare(id),neutral::Type::Ptr,{}, {},0,{val(p),val(bytes)}});
    }
    void select(std::string id,V cond,V yes,V no){
        emit({"select",bare(id),nt(yes.ty),{}, {},0,{val(cond),val(yes),val(no)}});
    }
    void phi(std::string id,Ty t,const std::vector<std::pair<std::string,V>>& incoming){
        std::vector<neutral::Value> values;
        for(const auto& [pred,datum]:incoming){auto v=val(datum);v.incoming=pred;values.push_back(std::move(v));}
        emit({"phi",bare(id),nt(t),{}, {},0,std::move(values)});
    }
    void jump(const std::string& dest){
        emit({"br",{},neutral::Type::Void,{}, {},0,{neutral::block(dest)}});dead=true;
    }
    void branch(V c,const std::string& t,const std::string& f){
        c=cast(c,Ty::Bool);
        emit({"br",{},neutral::Type::Void,{}, {},0,{val(c),neutral::block(t),neutral::block(f)}});dead=true;
    }
    void begin(const std::string& lab){activeNeutral.blocks.push_back({lab,{}});dead=false;labelNow=lab;}
    void directRet(V v){
        if(v.ty==Ty::Void)emit({"ret",{},neutral::Type::Void,{}, {},0,{}});
        else emit({"ret",{},neutral::Type::Void,{}, {},0,{val(v)}});
        dead=true;
    }
    void ret(V v) {
        if(result!=Ty::Void)v=cast(v,result);
        if(hasRootScope)invoke("",Ty::Void,"kya_root_end",{{Ty::Int,scopeId}});
        directRet(result==Ty::Void?V{Ty::Void,""}:v);
    }
    std::string new_string(const std::string& str){
        auto id=strings.size();auto name="@.kya.str."+std::to_string(id);
        strings.push_back({name,str});
        return name;
    }
    V cast(V from,Ty to){
        if(to==from.ty)return from;
        if(from.ty==Ty::Unknown)fail(0,"unknown value type");
        if(to==Ty::Any||to==Ty::Unknown||to==Ty::Nil){
            if(from.ty==Ty::Nil)return {Ty::Any,"zeroinitializer"};
            auto bits=from.v;
            if(from.ty==Ty::Float){bits=tmp();convert(bits,"bitcast",Ty::Int,from);}
            else if(from.ty==Ty::Bool){bits=tmp();convert(bits,"zext",Ty::Int,from);}
            else if(from.ty==Ty::I32){bits=tmp();convert(bits,"sext",Ty::Int,from);}
            else if(from.ty==Ty::Str||from.ty==Ty::Ptr){bits=tmp();convert(bits,"ptrtoint",Ty::Int,from);}
            auto tag=(from.ty==Ty::Int||from.ty==Ty::I32)?1:(from.ty==Ty::Float)?2:(from.ty==Ty::Bool)?3:(from.ty==Ty::Ptr)?5:4;
            auto a=tmp();insert(a,{Ty::Any,"poison"},{Ty::Int,std::to_string(tag)},0);
            auto b=tmp();insert(b,{Ty::Any,a},{Ty::Int,bits},1);
            return {Ty::Any,b};
        }
        if(from.ty==Ty::Any||from.ty==Ty::Nil){
            auto input=from.ty==Ty::Nil?"zeroinitializer":from.v;
            auto valuePtr=tmp();stack(valuePtr,Ty::Any);save({Ty::Any,input},valuePtr);
            if(to==Ty::I32){auto x=tmp();invoke(x,Ty::Int,"kya_as_int",{{Ty::Ptr,valuePtr}});auto y=tmp();convert(y,"trunc",Ty::I32,{Ty::Int,x});return {to,y};}
            auto function=to==Ty::Int?"kya_as_int":to==Ty::Float?"kya_as_float":to==Ty::Bool?"kya_as_bool":to==Ty::Str?"kya_as_str":to==Ty::Ptr?"kya_as_ptr":"";
            if(std::string_view(function).empty())fail(0,"unsupported conversion from dynamic");
            auto x=tmp();invoke(x,to,function,{{Ty::Ptr,valuePtr}});return {to,x};
        }
        if(to==Ty::Float&&(from.ty==Ty::Int||from.ty==Ty::I32)){
            auto x=tmp();convert(x,"sitofp",to,from);return {to,x};
        }
        if(to==Ty::Int&&from.ty==Ty::I32){auto x=tmp();convert(x,"sext",to,from);return {to,x};}
        if(to==Ty::I32&&from.ty==Ty::Int){auto x=tmp();convert(x,"trunc",to,from);return {to,x};}
        if(to==Ty::Int&&from.ty==Ty::Bool){auto x=tmp();convert(x,"zext",to,from);return {to,x};}
        if(to==Ty::Int&&from.ty==Ty::Float){auto x=tmp();convert(x,"fptosi",to,from);return {to,x};}
        if(to==Ty::I32&&from.ty==Ty::Bool){auto x=tmp();convert(x,"zext",to,from);return {to,x};}
        if(to==Ty::Bool&&from.ty==Ty::Int){auto x=tmp();emitCompare(x,"ne",from,{Ty::Int,"0"});return {to,x};}
        if(to==Ty::Bool&&from.ty==Ty::I32){auto x=tmp();emitCompare(x,"ne",from,{Ty::I32,"0"});return {to,x};}
        if(to==Ty::Bool&&from.ty==Ty::Float){auto x=tmp();emitCompare(x,"une",from,{Ty::Float,"0.0"},true);return {to,x};}
        if(to==Ty::Bool&&(from.ty==Ty::Str||from.ty==Ty::Ptr)){auto x=tmp();emitCompare(x,"ne",from,{from.ty,"null"});return {to,x};}
        if(to==Ty::Float&&from.ty==Ty::Bool){return cast(cast(from,Ty::Int),Ty::Float);}
        fail(0,"unsupported implicit cast "+tyname(from.ty)+" -> "+tyname(to));
    }
    V eval(const Node& n){
        switch(n.k){
        case K::Num:{
            if(n.s.find('.')==std::string::npos){
                try {long long value=std::stoll(n.s);return {Ty::Int,std::to_string(value)};}
                catch(...){fail(n.line,"integer literal exceeds signed 64-bit range");}
            }
            double x=0;
            try {x=std::stod(n.s);}catch(...){fail(n.line,"invalid float literal");}
            std::ostringstream f;f<<std::hexfloat<<x;
            // LLVM's textual parser accepts ordinary decimal FP constants.
            std::ostringstream dec;dec<<std::setprecision(17)<<x;
            auto s=dec.str();if(s.find('.')==std::string::npos&&s.find('e')==std::string::npos)s+=".0";
            return {Ty::Float,s};
        }
        case K::Text:{
            auto name=new_string(n.s);auto x=tmp();address(x,name);return {Ty::Str,x};
        }
        case K::Truth:return {Ty::Bool,n.s=="true"?"true":"false"};
        case K::Nil:return {Ty::Nil,"zeroinitializer"};
        case K::Name:{auto name=resolve(vars,n.s);if(!slots.contains(name))fail(n.line,"unknown variable '"+n.s+"'");
            auto ty=vars.ty.at(name);auto x=tmp();readSlot(x,ty,slots.at(name));return {ty,x};}
        case K::Unary:{
            auto v=eval(*n.args[0]);
            if(n.s=="not"){v=cast(v,Ty::Bool);auto x=tmp();mathOp(x,"xor",Ty::Bool,v,{Ty::Bool,"true"});return {Ty::Bool,x};}
            if(n.s=="+")return v;
            if(v.ty==Ty::Int||v.ty==Ty::I32){auto x=tmp();mathOp(x,"sub",v.ty,{v.ty,"0"},v,guardedVariant?"":"nsw");return {v.ty,x};}
            if(v.ty==Ty::Float){auto x=tmp();emit({"fneg",bare(x),neutral::Type::F64,{},aggressiveFP?"fast":"",0,{val(v)}});return {Ty::Float,x};}
            return arithmetic("-",{Ty::Int,"0"},v,n.line);
        }
        case K::Binary:{
            if(n.s=="and"||n.s=="or"){
                auto a=cast(eval(*n.args[0]),Ty::Bool);
                auto lhs=labelNow;
                auto rhsLabel=blk("logic.rhs.");auto endLabel=blk("logic.end.");
                if(n.s=="and")branch(a,rhsLabel,endLabel);else branch(a,endLabel,rhsLabel);
                begin(rhsLabel);
                auto b=cast(eval(*n.args[1]),Ty::Bool);auto rhsEnd=labelNow;
                if(!dead)jump(endLabel);
                begin(endLabel);auto x=tmp();
                phi(x,Ty::Bool,{{lhs,{Ty::Bool,n.s=="and"?"false":"true"}},{rhsEnd,b}});
                return {Ty::Bool,x};
            }
            if(n.s=="..")fail(n.line,"range expression only valid in for");
            auto a=eval(*n.args[0]);auto b=eval(*n.args[1]);
            return arithmetic(n.s,a,b,n.line);
        }
        case K::Call:{
            if(n.s=="print"||n.s=="write"){
                if(n.args.size()!=1)fail(n.line,n.s+" expects one argument");
                auto v=cast(eval(*n.args[0]),Ty::Any);
                auto addr=tmp();stack(addr,Ty::Any);save(v,addr);
                invoke("",Ty::Void,"kya_print",{{Ty::Ptr,addr},{Ty::Bool,n.s=="print"?"true":"false"}});
                return {Ty::Void,""};
            }
            if(n.s=="swap") {
                if(n.args.size()!=2||n.args[0]->k!=K::Name||n.args[1]->k!=K::Name)fail(n.line,"swap expects two named variables");
                auto a=resolve(vars,n.args[0]->s),b=resolve(vars,n.args[1]->s);
                if(!slots.contains(a)||!slots.contains(b))fail(n.line,"swap requires declared variables");
                if(vars.ty.at(a)!=vars.ty.at(b))fail(n.line,"swap requires variables with identical storage types");
                if(a!=b){auto t=vars.ty.at(a);auto aa=tmp(),bb=tmp();
                    readSlot(aa,t,slots.at(a));
                    readSlot(bb,t,slots.at(b));
                    save({t,bb},slots.at(a));
                    save({t,aa},slots.at(b));}
                return {Ty::Void,""};
            }
            if(n.s=="assume"){
                if(n.args.size()!=1)fail(n.line,"assume expects one expression");
                auto v=cast(eval(*n.args[0]),Ty::Bool);
                emit({"assume",{},neutral::Type::Void,{}, {},0,{val(v)}});return {Ty::Void,""};
            }
            if(n.s=="expect"){
                if(n.args.size()!=2)fail(n.line,"expect expects condition, bool");
                auto c=cast(eval(*n.args[0]),Ty::Bool),e=cast(eval(*n.args[1]),Ty::Bool);
                auto x=tmp();emit({"expect",bare(x),neutral::Type::I1,{}, {},0,{val(c),val(e)}});return {Ty::Bool,x};
            }
            if(n.s=="unreachable"){
                if(!n.args.empty())fail(n.line,"unreachable expects zero arguments");
                emit({"unreachable",{},neutral::Type::Void,{}, {},0,{}});dead=true;return {Ty::Void,""};
            }
            if(n.s=="alloc"){
                if(n.args.size()!=1)fail(n.line,"alloc expects size in bytes");
                auto size=cast(eval(*n.args[0]),Ty::Int);
                auto x=tmp();invoke(x,Ty::Ptr,"kya_alloc",{size});return {Ty::Ptr,x};
            }
            if(n.s=="free"){
                if(n.args.size()!=1)fail(n.line,"free expects pointer");
                auto p=cast(eval(*n.args[0]),Ty::Ptr);
                invoke("",Ty::Void,"kya_free",{p});return {Ty::Void,""};
            }
            if(n.s=="offset"){
                if(n.args.size()!=2)fail(n.line,"offset expects pointer, byteOffset");
                auto p=cast(eval(*n.args[0]),Ty::Ptr),o=cast(eval(*n.args[1]),Ty::Int);
                auto x=tmp();ptradd(x,p,o);return {Ty::Ptr,x};
            }
            if(n.s=="load_i64"){
                if(n.args.size()!=1)fail(n.line,"load_i64 expects pointer");
                auto p=cast(eval(*n.args[0]),Ty::Ptr);auto x=tmp();
                readSlot(x,Ty::Int,p.v,1);return {Ty::Int,x};
            }
            if(n.s=="store_i64"){
                if(n.args.size()!=2)fail(n.line,"store_i64 expects pointer, value");
                auto p=cast(eval(*n.args[0]),Ty::Ptr),v=cast(eval(*n.args[1]),Ty::Int);
                save(v,p.v,1);return {Ty::Void,""};
            }
            if(n.s=="arena_new"){
                if(n.args.size()!=1)fail(n.line,"arena_new expects initial chunk capacity");
                auto size=cast(eval(*n.args[0]),Ty::Int);auto x=tmp();
                invoke(x,Ty::Ptr,"kya_arena_new",{size});return {Ty::Ptr,x};
            }
            if(n.s=="arena_alloc"){
                if(n.args.size()!=2)fail(n.line,"arena_alloc expects arena and byte count");
                auto arena=cast(eval(*n.args[0]),Ty::Ptr),size=cast(eval(*n.args[1]),Ty::Int);
                auto x=tmp();invoke(x,Ty::Ptr,"kya_arena_alloc",{arena,size});return {Ty::Ptr,x};
            }
            if(n.s=="arena_reset"||n.s=="arena_drop"){
                if(n.args.size()!=1)fail(n.line,n.s+" expects arena handle");
                auto a=cast(eval(*n.args[0]),Ty::Ptr);
                invoke("",Ty::Void,"kya_"+n.s,{a});return {Ty::Void,""};
            }
            if(n.s=="arena_used"){
                if(n.args.size()!=1)fail(n.line,"arena_used expects arena handle");
                auto a=cast(eval(*n.args[0]),Ty::Ptr);auto x=tmp();
                invoke(x,Ty::Int,"kya_arena_used",{a});return {Ty::Int,x};
            }
            if(n.s=="gc_bytes"||n.s=="gc_objects"||n.s=="guard_hits"||n.s=="guard_misses"){
                if(!n.args.empty())fail(n.line,n.s+" expects zero arguments");
                auto x=tmp();invoke(x,Ty::Int,"kya_"+n.s,{});return {Ty::Int,x};
            }
            if(n.s=="vacuum") {
                if(!n.args.empty())fail(n.line,"vacuum expects zero arguments");
                auto x=tmp();invoke(x,Ty::Int,"kya_vacuum",{});return {Ty::Int,x};
            }
            if(n.s=="clock_ns"){
                if(!n.args.empty())fail(n.line,"clock_ns expects no arguments");
                auto x=tmp();invoke(x,Ty::Int,"kya_clock_ns",{});return {Ty::Int,x};
            }
            auto it=sig.find(n.s);
            if(it==sig.end())fail(n.line,"unknown function '"+n.s+"'");
            auto& s=it->second;
            if(n.args.size()!=s.args.size())fail(n.line,"wrong number of arguments for '"+n.s+"'");
            std::vector<V> evaluated;
            for(size_t i=0;i<n.args.size();++i)
                evaluated.push_back(cast(eval(*n.args[i]),s.args[i]));
            if(guarded.contains(n.s)&&!guarded.at(n.s).empty()&&!s.external)
                return guardedCall(n.s,evaluated);
            auto fn=s.external?n.s:"kya_"+n.s;
            if(s.ret==Ty::Void){invoke("",Ty::Void,fn,evaluated);return {Ty::Void,""};}
            auto x=tmp();invoke(x,s.ret,fn,evaluated);return protect({s.ret,x});
        }
        default:fail(n.line,"non-expression in expression context");
        }
    }
    // Runtime tag-based speculative dispatch. Every operand is evaluated once;
    // each successful guard invokes a type-specialized native function, while
    // every mismatch goes through the unmodified generic implementation.
    V guardedCall(const std::string& name,const std::vector<V>& evaluated){
        const auto& original=sig.at(name);
        const auto& choices=guarded.at(name);
        std::vector<std::pair<std::string,V>> incoming;
        auto finish=blk("guard.join.");
        for(const auto& candidate:choices){
            auto fast=blk("guard.fast.");auto next=blk("guard.next.");
            std::vector<V> params=evaluated;
            V condition{Ty::Bool,"true"};
            for(size_t j=0;j<evaluated.size();++j){
                if(original.args[j]!=Ty::Any||candidate.args[j]==Ty::Any)continue;
                auto tag=tmp();extract(tag,evaluated[j],0);
                auto check=tmp();emitCompare(check,"eq",{Ty::Int,tag},{Ty::Int,std::to_string(candidate.args[j]==Ty::Int?1:2)});
                if(condition.v=="true")condition={Ty::Bool,check};
                else{auto both=tmp();mathOp(both,"and",Ty::Bool,condition,{Ty::Bool,check});condition={Ty::Bool,both};}
            }
            branch(condition,fast,next);
            begin(fast);
            invoke("",Ty::Void,"kya_guard_hit",{});
            std::vector<V> args;
            for(size_t j=0;j<params.size();++j){
                V v=params[j];
                if(original.args[j]==Ty::Any&&candidate.args[j]!=Ty::Any){
                    auto bits=tmp();extract(bits,v,1);
                    v={Ty::Int,bits};
                    if(candidate.args[j]==Ty::Float){auto fp=tmp();convert(fp,"bitcast",Ty::Float,{Ty::Int,bits});v={Ty::Float,fp};}
                }
                args.push_back(v);
            }
            V resultValue{Ty::Void,""};const auto ret=sig.at(candidate.name).ret;
            if(ret==Ty::Void)invoke("",Ty::Void,"kya_"+candidate.name,args);
            else{auto x=tmp();invoke(x,ret,"kya_"+candidate.name,args);resultValue={ret,x};}
            if(original.ret!=Ty::Void)resultValue=cast(resultValue,original.ret);
            auto predecessor=labelNow;jump(finish);
            if(original.ret!=Ty::Void)incoming.push_back({predecessor,resultValue});
            begin(next);
        }
        invoke("",Ty::Void,"kya_guard_miss",{});
        const auto& args=evaluated;
        V generic{Ty::Void,""};
        if(original.ret==Ty::Void)invoke("",Ty::Void,"kya_"+name,args);
        else{auto x=tmp();invoke(x,original.ret,"kya_"+name,args);generic={original.ret,x};}
        auto predecessor=labelNow;jump(finish);
        if(original.ret!=Ty::Void)incoming.push_back({predecessor,generic});
        begin(finish);
        if(original.ret==Ty::Void)return {Ty::Void,""};
        auto combined=tmp();phi(combined,original.ret,incoming);return protect({original.ret,combined});
    }
    V arithmetic(const std::string& op,V a,V b,int ln){
        bool compare=op=="=="||op=="!="||op=="<"||op==">"||op=="<="||op==">=";
        bool inty=(a.ty==Ty::Int||a.ty==Ty::I32)&&(b.ty==Ty::Int||b.ty==Ty::I32);
        bool numeric=(a.ty==Ty::Int||a.ty==Ty::I32||a.ty==Ty::Float)&&(b.ty==Ty::Int||b.ty==Ty::I32||b.ty==Ty::Float);
        if(numeric){
            if(op=="**"){
                if(inty){a=cast(a,Ty::Int);b=cast(b,Ty::Int);auto x=tmp();invoke(x,Ty::Int,"kya_powi",{a,b});return {Ty::Int,x};}
                a=cast(a,Ty::Float);b=cast(b,Ty::Float);auto x=tmp();emit({"pow",bare(x),neutral::Type::F64,{},aggressiveFP?"fast":"",0,{val(a),val(b)}});return {Ty::Float,x};
            }
            if(op=="/"||(!inty&&op!="//"&&op!="%")){
                if(op=="//"||op=="%")fail(ln,"// and % require integer operands");
                a=cast(a,Ty::Float);b=cast(b,Ty::Float);
                if(compare){
                    std::string cmp=op=="=="?"oeq":op=="!="?"une":op=="<"?"olt":op==">"?"ogt":op=="<="?"ole":"oge";
                    auto x=tmp();emitCompare(x,cmp,a,b,true,aggressiveFP?"fast":"");return {Ty::Bool,x};
                }
                auto opcode=op=="+"?"fadd":op=="-"?"fsub":op=="*"?"fmul":"fdiv";
                auto x=tmp();mathOp(x,opcode,Ty::Float,a,b,aggressiveFP?"fast":"");return {Ty::Float,x};
            }
            a=cast(a,Ty::Int);b=cast(b,Ty::Int);
            if(compare){
                std::string cmp=op=="=="?"eq":op=="!="?"ne":op=="<"?"slt":op==">"?"sgt":op=="<="?"sle":"sge";
                auto x=tmp();emitCompare(x,cmp,a,b);return {Ty::Bool,x};
            }
            auto opcode=op=="+"?"add":op=="-"?"sub":op=="*"?"mul":op=="//"?"sdiv":op=="%"?"srem":"";
            if(std::string_view(opcode).empty())fail(ln,"unsupported numeric operator '"+op+"'");
            auto x=tmp();mathOp(x,opcode,Ty::Int,a,b,(!guardedVariant&&(op=="+"||op=="-"||op=="*"))?"nsw":"");return {Ty::Int,x};
        }
        // Dynamically typed operations are tagged; monomorphic operands stay unboxed.
        auto lhs=cast(a,Ty::Any),rhs=cast(b,Ty::Any);
        const std::map<std::string,int> ids={{"+",1},{"-",2},{"*",3},{"/",4},{"//",5},{"%",6},{"**",7},{"==",8},{"!=",9},{"<",10},{"<=",11},{">",12},{">=",13}};
        if(!ids.contains(op))fail(ln,"unsupported operator '"+op+"'");
        auto pa=tmp(),pb=tmp(),po=tmp();
        stack(pa,Ty::Any);stack(pb,Ty::Any);stack(po,Ty::Any);
        save(lhs,pa);save(rhs,pb);
        invoke("",Ty::Void,"kya_binary",{{Ty::I32,std::to_string(ids.at(op))},{Ty::Ptr,pa},{Ty::Ptr,pb},{Ty::Ptr,po}});
        auto x=tmp();readSlot(x,Ty::Any,po);
        if(compare){auto z=cast({Ty::Any,x},Ty::Bool);return z;}
        return protect({Ty::Any,x});
    }
    void statements(const std::vector<NP>& body){for(auto& n:body){if(dead)break;stmt(*n);}}
    void stmt(const Node& n){
        std::string statementRoots;
        if((n.k==K::Let||n.k==K::Assign||n.k==K::Eval)&&!n.args.empty())
            statementRoots=beginTemps(*n.args[0]);
        switch(n.k){
        case K::Let:case K::Assign:{auto name=resolve(vars,n.s);auto t=vars.ty.at(name);
            auto v=cast(eval(*n.args[0]),t);save(v,slots.at(name));break;}
        case K::Alias:break; // Alias uses its target storage; no runtime operation.
        case K::Eval:{eval(*n.args[0]);break;}
        case K::Pass:break;
        case K::Return:{if(result==Ty::Void){if(!n.args.empty())fail(n.line,"void function cannot return a value");ret({Ty::Void,""});}
            else {if(n.args.empty())fail(n.line,"non-void function requires a value");ret(eval(*n.args[0]));}break;}
        case K::If:{
            auto scope=beginTemps(*n.args[0]);auto cond=cast(eval(*n.args[0]),Ty::Bool);
            endTemps(scope);
            auto t=blk("if.then."),f=blk("if.else."),end=blk("if.end.");
            branch(cond,t,f);
            begin(t);statements(n.body);if(!dead)jump(end);
            begin(f);statements(n.otherwise);if(!dead)jump(end);
            begin(end);break;
        }
        case K::While:{
            auto condLab=blk("while.cond."),bodyLab=blk("while.body."),endLab=blk("while.end.");
            jump(condLab);begin(condLab);
            auto scope=beginTemps(*n.args[0]);auto cond=cast(eval(*n.args[0]),Ty::Bool);
            endTemps(scope);branch(cond,bodyLab,endLab);
            begin(bodyLab);loops.push_back({endLab,condLab});statements(n.body);loops.pop_back();if(!dead)jump(condLab);
            begin(endLab);break;
        }
        case K::For:{
            const Node& iterable=*n.args[0];
            const Node *start=nullptr,*stop=nullptr,*step=nullptr;
            if(iterable.k==K::Binary&&iterable.s==".."){start=iterable.args[0].get();stop=iterable.args[1].get();}
            else if(iterable.k==K::Call&&iterable.s=="range"){
                if(iterable.args.size()==1){stop=iterable.args[0].get();}
                else if(iterable.args.size()==2||iterable.args.size()==3){start=iterable.args[0].get();stop=iterable.args[1].get();if(iterable.args.size()==3)step=iterable.args[2].get();}
                else fail(n.line,"range accepts 1 to 3 arguments");
            } else fail(n.line,"expected range(...) or ..");
            auto slot=slots.at(n.s);
            V ini=start?cast(eval(*start),Ty::Int):V{Ty::Int,"0"};
            save(ini,slot);
            auto condLab=blk("for.cond."),bodyLab=blk("for.body."),stepLab=blk("for.step."),endLab=blk("for.end.");
            jump(condLab);begin(condLab);
            auto cur=tmp();readSlot(cur,Ty::Int,slot);
            auto limit=cast(eval(*stop),Ty::Int);
            auto stride=step?cast(eval(*step),Ty::Int):V{Ty::Int,"1"};
            auto positive=tmp();emitCompare(positive,"sgt",stride,{Ty::Int,"0"});
            auto less=tmp();emitCompare(less,"slt",{Ty::Int,cur},limit);
            auto more=tmp();emitCompare(more,"sgt",{Ty::Int,cur},limit);
            auto active=tmp();select(active,{Ty::Bool,positive},{Ty::Bool,less},{Ty::Bool,more});
            branch({Ty::Bool,active},bodyLab,endLab);
            begin(bodyLab);loops.push_back({endLab,stepLab});statements(n.body);loops.pop_back();if(!dead)jump(stepLab);
            begin(stepLab);
            auto current=tmp();readSlot(current,Ty::Int,slot);
            auto newStep=step?cast(eval(*step),Ty::Int):V{Ty::Int,"1"};
            auto inc=tmp();mathOp(inc,"add",Ty::Int,{Ty::Int,current},newStep,"nsw");
            save({Ty::Int,inc},slot);jump(condLab);begin(endLab);
            break;
        }
        case K::Break:case K::Continue:{
            if(loops.empty())fail(n.line,"break/continue outside loop");
            jump(n.k==K::Break?loops.back().first:loops.back().second);break;
        }
        default:fail(n.line,"unexpected statement in code generator");
        }
        if(!dead)endTemps(statementRoots);
    }
    void function(const std::string& symbol, const std::vector<NP>& body,
        const std::vector<std::pair<std::string,std::string>>& params,Ty returns) {
        next=0;blocks=0;dead=false;labelNow="entry";loops.clear();result=returns;scopeId.clear();hasRootScope=false;
        activeNeutral=neutral::Function{};activeNeutral.name=symbol;activeNeutral.result=nt(result);
        guardedVariant=symbol.find("__kyguard_")!=std::string::npos;
        vars=variables(body,params,sig);slots.clear();
        // A scope is required even in otherwise unboxed functions because an
        // expression may return a managed value without declaring a variable.
        hasRootScope=true;
        for(size_t i=0;i<params.size();++i)
            activeNeutral.params.emplace_back("p"+std::to_string(i),nt(parse_ty(params[i].second,1)));
        begin("entry");
        if(hasRootScope){scopeId=tmp();invoke(scopeId,Ty::Int,"kya_root_scope",{});}
        for(auto& [name,ty]:vars.ty){
            auto slot="%slot."+name;slots[name]=slot;
            stack(slot,ty);
            // Deterministic initial values for cross-branch locals.
            std::string zero=ty==Ty::Float?"0.0":(ty==Ty::Str||ty==Ty::Ptr)?"null":(ty==Ty::Any||ty==Ty::Nil)?"zeroinitializer":"0";
            save({ty,zero},slot);
            if(ty==Ty::Any||ty==Ty::Nil||ty==Ty::Str){
                invoke("",Ty::Void,"kya_root_register",{{Ty::Ptr,slot},{Ty::I32,ty==Ty::Str?"2":"1"}});
            }
        }
        for(size_t i=0;i<params.size();++i){auto name=params[i].first;auto ty=parse_ty(params[i].second,1);
            save({ty,"%p"+std::to_string(i)},slots.at(name));}
        statements(body);
        if(!dead){
            if(hasRootScope)invoke("",Ty::Void,"kya_root_end",{{Ty::Int,scopeId}});
            if(result==Ty::Void)directRet({Ty::Void,""});
            else if(result==Ty::Any)directRet({Ty::Any,"zeroinitializer"});
            else if(result==Ty::Float)directRet({Ty::Float,"0.0"});
            else if(result==Ty::Str||result==Ty::Ptr)directRet({result,"null"});
            else directRet({result,"0"});
        }
        neutralModule.funcs.push_back(std::move(activeNeutral));
    }
    neutral::Module module(const std::vector<NP>& program){
        for(const auto& n:program)if(n->k==K::Func)functions[n->s]=n.get();
        for(const auto& n:program)if(n->k==K::Func)
            function("kya_"+n->s,n->body,n->params,sig.at(n->s).ret);
        std::vector<NP> top;
        for(const auto& n:program)if(n->k!=K::Func&&n->k!=K::Extern)top.push_back(lower(*n));
        function("kya_top",top,{},Ty::Void);
        // Runtime and C ABI declarations are native KA-HX signatures.
        const auto external=[&](std::string symbol,Ty result,std::initializer_list<Ty> args){
            neutral::Extern ext;ext.name=std::move(symbol);ext.result=nt(result);
            for(Ty t:args)ext.params.push_back(nt(t));
            neutralModule.externs.push_back(std::move(ext));
        };
        external("kya_print",Ty::Void,{Ty::Ptr,Ty::Bool});
        external("kya_binary",Ty::Void,{Ty::I32,Ty::Ptr,Ty::Ptr,Ty::Ptr});
        external("kya_as_int",Ty::Int,{Ty::Ptr});
        external("kya_as_float",Ty::Float,{Ty::Ptr});
        external("kya_as_bool",Ty::Bool,{Ty::Ptr});
        external("kya_as_str",Ty::Str,{Ty::Ptr});
        external("kya_powi",Ty::Int,{Ty::Int,Ty::Int});
        external("kya_clock_ns",Ty::Int,{});
        external("kya_as_ptr",Ty::Ptr,{Ty::Ptr});
        external("kya_alloc",Ty::Ptr,{Ty::Int});
        external("kya_root_scope",Ty::Int,{});
        external("kya_root_register",Ty::Void,{Ty::Ptr,Ty::I32});
        external("kya_root_end",Ty::Void,{Ty::Int});
        external("kya_vacuum",Ty::Int,{});
        external("kya_arena_new",Ty::Ptr,{Ty::Int});
        external("kya_arena_alloc",Ty::Ptr,{Ty::Ptr,Ty::Int});
        external("kya_arena_reset",Ty::Void,{Ty::Ptr});
        external("kya_arena_drop",Ty::Void,{Ty::Ptr});
        external("kya_arena_used",Ty::Int,{Ty::Ptr});
        external("kya_gc_objects",Ty::Int,{});
        external("kya_gc_bytes",Ty::Int,{});
        external("kya_free",Ty::Void,{Ty::Ptr});
        external("kya_guard_hit",Ty::Void,{});
        external("kya_guard_miss",Ty::Void,{});
        external("kya_guard_hits",Ty::Int,{});
        external("kya_guard_misses",Ty::Int,{});
        for(const auto& [name,s]:sig)if(s.external){
            neutral::Extern ext;ext.name=name;ext.result=nt(s.ret);
            for(Ty t:s.args)ext.params.push_back(nt(t));
            neutralModule.externs.push_back(std::move(ext));
        }
        for(const auto& [name,text]:strings)
            neutralModule.globals.push_back({name.substr(1),text+std::string(1,'\0')});
        // Main is also a neutral KA-HX function, never appended as LLVM text.
        neutral::Function entry;entry.name="main";entry.result=neutral::Type::I32;
        entry.blocks.push_back({"entry",{}});
        auto& ops=entry.blocks.back().ops;
        ops.push_back({"call",{},neutral::Type::Void,"kya_top",{},0,{}});
        if(sig.contains("main")&&!sig.at("main").external){
            const auto& s=sig.at("main");
            if(!s.args.empty())throw Error("Kaeya fn main must have zero parameters");
            if(s.ret==Ty::Int){
                ops.push_back({"call","kyexit",neutral::Type::I64,"kya_main",{},0,{}});
                ops.push_back({"trunc","kyrc",neutral::Type::I32,{}, {},0,{neutral::val(neutral::Type::I64,"%kyexit")}});
                ops.push_back({"ret",{},neutral::Type::Void,{}, {},0,{neutral::val(neutral::Type::I32,"%kyrc")}});
            }else if(s.ret==Ty::I32){
                ops.push_back({"call","kyrc",neutral::Type::I32,"kya_main",{},0,{}});
                ops.push_back({"ret",{},neutral::Type::Void,{}, {},0,{neutral::val(neutral::Type::I32,"%kyrc")}});
            }else{
                ops.push_back({"call",s.ret==Ty::Void?"":"kyignored",nt(s.ret),"kya_main",{},0,{}});
                ops.push_back({"ret",{},neutral::Type::Void,{}, {},0,{neutral::val(neutral::Type::I32,"0")}});
            }
        }else ops.push_back({"ret",{},neutral::Type::Void,{}, {},0,{neutral::val(neutral::Type::I32,"0")}});
        neutralModule.funcs.push_back(std::move(entry));
        if(hxOptimize)neutral::optimize(neutralModule);
        neutralModule.verify();
        return std::move(neutralModule);
    }
};
std::string quote(const std::string& p){
#ifdef _WIN32
    std::string out="\"";for(char c:p){if(c=='"')out+='\\';out+=c;}return out+'"';
#else
    std::string out="'";for(char c:p){if(c=='\'')out+="'\\''";else out+=c;}return out+'\'';
#endif
}
std::string read(const fs::path& f){std::ifstream in(f,std::ios::binary);if(!in)throw Error("cannot read "+f.string());return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};}
void write(const fs::path& f,const std::string& s){std::ofstream out(f,std::ios::binary);if(!out)throw Error("cannot write "+f.string());out<<s;}
void help(){std::cout<<R"(Kaeya 0.5 — C++26 native AOT compiler
Usage: kaeya build FILE.kya [-o EXEC] [options]
       kaeya run FILE.kya [options]
       kaeya check FILE.kya [--emit-ast PATH] [--emit-hex PATH]
       kaeya lex FILE.kya
       kaeya assemble FILE.khex [-o EXEC] [options]
       kaeya runhex FILE.khex [-o EXEC] [options]
       kaeya verifyhex FILE.khex
       kaeya targets
Options:
  --emit-ast PATH    Export lattice-graph AST (.dot)
  --emit-hex PATH    Export opcode-addressed Hex-ASM IR (.khex)
  --emit-llvm PATH   Export LLVM textual IR (.ll)
  --emit-asm PATH    Export target assembly (.s)
  --emit-obj PATH    Export target object (.o/.obj)
  --object-only      Compile object without linking (cross-target friendly)
  --emit-runtime-obj PATH  Separately compile the runtime for a target
  --target NAME      Target preset (see kaeya targets), or Clang triple
  --sdk DIR          macOS SDK (-isysroot) for cross-platform linking
  --sysroot DIR      Non-Apple target sysroot
  --runtime PATH     Override bundled runtime source file
  --linker lld|system Select LLD or platform linker (default: system)
  --min-macos VERSION Set minimum macOS deployment target
  --clang PATH       clang driver (default: clang)
  --opt 0|1|2|3     Native optimization level (default: 3)
  --cpu native       Host-specific ISA scheduling and vectorization
  --lto              Enable thin LTO for final link
  --fast-math        Enable reassociation/fast FP (non-IEEE strict)
  --no-hx-opt        Disable KA-HX SSA CSE/DCE for differential verification
  --no-specialize    Disable call-site specialization and speculative guards
  --pgo-generate     Instrument for profile generation
  --pgo-use PATH     Use merged .profdata instrumentation profile
  --help             Show this help
  Windows PE32+ .exe and macOS Mach-O links require platform-native or cross SDK libraries.
)";}
#ifndef KYA_RUNTIME_PATH
#define KYA_RUNTIME_PATH "runtime/kaeya_rt.c"
#endif
int execute(int argc,char** argv){
    if(argc==1){help();return 0;}
    std::string mode=argv[1];if(mode=="--help"||mode=="-h"){help();return 0;}
    if(mode=="targets"||mode=="--list-targets"){std::cout<<platform::target_catalog();return 0;}
    if(mode!="build"&&mode!="run"&&mode!="check"&&mode!="lex"&&mode!="assemble"&&mode!="runhex"&&mode!="verifyhex")throw Error("expected build, run, check, lex, assemble, runhex, verifyhex or targets");
    if(argc<3)throw Error("source file is required");
    fs::path source=argv[2];
    bool fromHex=mode=="assemble"||mode=="runhex"||mode=="verifyhex";
    if(source.extension()!=(fromHex?".khex":".kya"))throw Error(fromHex?"assembler input must be .khex":"Kaeya source must use .kya extension");
    fs::path outfile=source;outfile.replace_extension("");
    bool explicitOutput=false;
    std::string target,sysroot,sdk,runtimeOverride,linker="system",macMin,clang="clang",opt="3",pgo;
    bool lto=false,fastmath=false,cpu=false,pgo_gen=false,objectOnly=false,hxOpt=true,specialize=true;
    std::optional<fs::path> ast,hex,llvm,asmfile,obj,runtimeObj;
    for(int i=3;i<argc;++i){std::string arg=argv[i];
        auto next=[&](){if(i+1>=argc)throw Error("missing value for "+arg);return std::string(argv[++i]);};
        if(arg=="-o"){outfile=next();explicitOutput=true;}else if(arg=="--target")target=next();else if(arg=="--sysroot")sysroot=next();
        else if(arg=="--sdk")sdk=next();else if(arg=="--runtime")runtimeOverride=next();
        else if(arg=="--linker")linker=next();else if(arg=="--min-macos")macMin=next();
        else if(arg=="--clang")clang=next();else if(arg=="--opt")opt=next();else if(arg=="--cpu"){if(next()!="native")throw Error("only --cpu native is supported");cpu=true;}
        else if(arg=="--emit-ast")ast=next();else if(arg=="--emit-hex")hex=next();
        else if(arg=="--emit-llvm")llvm=next();else if(arg=="--emit-asm")asmfile=next();else if(arg=="--emit-obj")obj=next();
        else if(arg=="--emit-runtime-obj")runtimeObj=next();
        else if(arg=="--object-only")objectOnly=true;else if(arg=="--lto")lto=true;else if(arg=="--fast-math")fastmath=true;
        else if(arg=="--pgo-generate")pgo_gen=true;else if(arg=="--pgo-use")pgo=next();
        else if(arg=="--no-hx-opt")hxOpt=false;else if(arg=="--no-specialize")specialize=false;
        else throw Error("unknown argument: "+arg);
    }
    target=platform::canonical(target);
    const auto targetOS=platform::classify(target);
    if(targetOS==platform::OS::Windows && !objectOnly && (!explicitOutput||outfile.extension().empty()))
        outfile+=platform::executable_suffix(targetOS);
    if(!sdk.empty()&&targetOS!=platform::OS::MacOS)throw Error("--sdk is only valid for macOS targets; use --sysroot otherwise");
    if(!sdk.empty()&&!fs::is_directory(sdk))throw Error("macOS SDK directory does not exist: "+sdk);
    if(!sysroot.empty()&&!fs::is_directory(sysroot))throw Error("sysroot directory does not exist: "+sysroot);
    if(cpu&&!target.empty())throw Error("--cpu native requires an implicit host target (omit --target)");
    if(linker!="system"&&linker!="lld")throw Error("--linker expects system or lld");
    if(!macMin.empty()){
        if(targetOS!=platform::OS::MacOS)throw Error("--min-macos only supports macOS targets");
        if(macMin.front()=='.'||macMin.back()=='.'||!std::all_of(macMin.begin(),macMin.end(),[](unsigned char c){return std::isdigit(c)||c=='.';}))
            throw Error("--min-macos expects numeric VERSION such as 12.0");
    }
    if((mode=="run"||mode=="runhex")&&platform::is_cross_os(target))throw Error("cannot run a cross-target executable on this host; use build/assemble");
    if(opt!="0"&&opt!="1"&&opt!="2"&&opt!="3")throw Error("--opt expects 0,1,2,3");
    if(pgo_gen&&!pgo.empty())throw Error("choose one of --pgo-generate and --pgo-use");
    std::string ir;
    if(fromHex){
        auto mod=neutral::Module::decode(read(source));
        if(hex)write(*hex,mod.encode());
        if(mode=="verifyhex"){std::cout<<"Kaeya: .khex SSA/CFG/type verification passed: "<<source<<"\n";return 0;}
        ir=mod.llvm();
    } else {
    auto toks=lex(read(source));
    if(mode=="lex"){
        for(auto& tk:toks)std::cout<<tk.line<<":"<<tk.col<<" "<<static_cast<int>(tk.type)<<" "<<tk.s<<"\n";
        return 0;
    }
    auto parsed=Parser{toks}.parse();
    if(ast)graph(parsed,*ast);
    auto program=lower_program(parsed);
    // KA-HX is emitted after semantic lowering, SSA construction and verification.
    Signatures sig;
    for(auto& n:program)if(n->k==K::Func||n->k==K::Extern){
        if(sig.contains(n->s))fail(n->line,"duplicate function '"+n->s+"'");
        if(n->s=="print"||n->s=="write"||n->s=="clock_ns"||n->s=="range"||n->s=="swap"||n->s=="alloc"||n->s=="free"||n->s=="arena_new"||n->s=="arena_alloc"||n->s=="arena_reset"||n->s=="arena_drop"||n->s=="arena_used"||n->s=="gc_bytes"||n->s=="gc_objects"||n->s=="offset"||n->s=="store_i64"||n->s=="load_i64"||n->s=="assume"||n->s=="expect"||n->s=="unreachable"||n->s=="vacuum"||n->s=="guard_hits"||n->s=="guard_misses")fail(n->line,"reserved builtin name");
        Signature s;for(auto& p:n->params)s.args.push_back(parse_ty(p.second,n->line));
        s.ret=parse_ty(n->typeName,n->line);s.external=n->k==K::Extern;
        if(s.external){
            if(s.ret==Ty::Any||s.ret==Ty::Nil)fail(n->line,"C ABI extern must have explicit return type");
            for(auto t:s.args)if(t==Ty::Any||t==Ty::Void)fail(n->line,"C ABI extern parameters require explicit concrete types");
        }
        if(!s.external){for(auto t:s.args)if(t==Ty::Void)fail(n->line,"void parameter is invalid");}
        sig[n->s]=std::move(s);
    }
    // Infer unannotated return types through a fixed-point call graph pass.
    // Annotated signatures remain binding; unresolved recursions degrade to dynamic.
    for(int pass=0;pass<12;++pass){
        bool changed=false;
        for(auto& n:program)if(n->k==K::Func&&n->typeName=="auto"){
            Vars v=variables(n->body,n->params,sig);
            Ty observed=infer_returns(n->body,v,sig);
            if(observed!=Ty::Unknown&&observed!=sig.at(n->s).ret){sig[n->s].ret=observed;changed=true;}
        }
        if(!changed)break;
    }
    for(auto& [name,s]:sig)if(s.ret==Ty::Unknown)s.ret=Ty::Any;
    std::map<std::string,std::vector<GuardVariant>> guarded;
    if(specialize){Specializer variants(program,sig);variants.run();variants.prepareGuards();guarded=std::move(variants.guarded);}
    Emitter emitter(sig,guarded,fastmath,hxOpt);
    neutral::Module neutralModule=emitter.module(program);
    if(hex)write(*hex,neutralModule.encode());
    ir=neutralModule.llvm();
    if(mode=="check") {std::cout<<"Kaeya: frontend/typing/neutral-IR checks passed: "<<source<<"\n";return 0;}
    }
    fs::path ll=llvm?*llvm:fs::path(outfile.string()+".ll");
    write(ll,ir);
    // Platform policy is applied solely by the backend driver. KA-HX remains target-neutral.
    std::vector<std::string> flags={"-O"+opt};
    if(!target.empty())flags.push_back("--target="+target);
    if(!sysroot.empty())flags.push_back("--sysroot="+sysroot);
    if(!sdk.empty()){flags.push_back("-isysroot");flags.push_back(sdk);}
    if(cpu)flags.push_back("-march=native");
    if(linker=="lld")flags.push_back("-fuse-ld=lld");
    if(targetOS==platform::OS::MacOS && (!target.empty()||!macMin.empty()))
        flags.push_back("-mmacosx-version-min="+(macMin.empty()?std::string("12.0"):macMin));
    if(lto){
        flags.push_back("-flto=thin");
#if defined(__linux__)
        if(targetOS==platform::OS::Linux)flags.push_back("-fuse-ld=lld");
#endif
    }
    if(fastmath)flags.push_back("-ffast-math");
    if(pgo_gen)flags.push_back("-fprofile-generate");
    if(!pgo.empty())flags.push_back("-fprofile-use="+pgo);
    auto command=[&](std::vector<std::string> tail){
        std::vector<std::string> args={clang};args.insert(args.end(),flags.begin(),flags.end());
        args.insert(args.end(),tail.begin(),tail.end());
        std::cerr<<"[kaeya]";
        for(const auto& a:args)std::cerr<<" "<<quote(a);
        std::cerr<<"\n";
        int rc=process::run(args);
        if(rc!=0)throw Error("native toolchain failed (exit "+std::to_string(rc)+")");
    };
    if(asmfile)command({"-S","-x","ir",ll.string(),"-o",asmfile->string()});
    if(objectOnly&&!obj)obj=fs::path(outfile.string()+platform::object_suffix(targetOS));
    if(obj)command({"-c","-x","ir",ll.string(),"-o",obj->string()});
    // Compile the optional runtime object with the *target* C ABI, including
    // platform CRT and SDK headers, even in --object-only mode.
    auto locateRuntime=[&]()->fs::path {
        if(!runtimeOverride.empty()){
            if(!fs::is_regular_file(runtimeOverride))throw Error("runtime source not found: "+runtimeOverride);
            return fs::weakly_canonical(runtimeOverride);
        }
        const auto binaryDir=fs::absolute(fs::path(argv[0])).parent_path();
        const std::vector<fs::path> candidates={
            binaryDir/"../runtime/kaeya_rt.c",
            binaryDir/"runtime/kaeya_rt.c",
            binaryDir/"../share/kaeya/kaeya_rt.c",
            binaryDir/"../share/kaeya/runtime/kaeya_rt.c",
            fs::current_path()/"runtime/kaeya_rt.c",
            fs::path(KYA_RUNTIME_PATH)
        };
        for(const auto& candidate:candidates)if(fs::is_regular_file(candidate))
            return fs::weakly_canonical(candidate);
        throw Error("cannot locate Kaeya runtime/kaeya_rt.c (use --runtime PATH)");
    };
    if(runtimeObj){
        const auto sourceRt=locateRuntime();
        command({"-c","-x","c","-std=c17",sourceRt.string(),"-o",runtimeObj->string()});
    }
    if(objectOnly){std::cout<<"Kaeya: native object: "<<*obj<<"\n";return 0;}
    if(platform::is_cross_os(target)){
        if(targetOS==platform::OS::MacOS&&sdk.empty())
            throw Error("macOS executable linking from another OS requires --sdk PATH with a compatible macOS SDK; use --object-only for Mach-O objects");
        if(targetOS==platform::OS::Windows&&sysroot.empty())
            throw Error("Windows cross-linking requires a Windows SDK/MSVC toolchain or MinGW sysroot (--sysroot DIR); use --object-only for COFF objects");
    }
    // Driver compiles runtime with target SDK/CRT, then links it with .khex-generated LLVM IR.
    // On Windows/MSVC and macOS libSystem, math functions are part of the platform CRT;
    // Linux toolchains conventionally require the explicit libm dependency.
    const auto runtime=locateRuntime();
    std::vector<std::string> link={"-x","ir",ll.string(),"-x","c","-std=c17",runtime.string()};
    if(targetOS==platform::OS::Linux)link.push_back("-lm");
    link.insert(link.end(),{"-o",outfile.string()});
    command(std::move(link));
    std::cout<<"Kaeya: "<<platform::platform_name(targetOS)<<" native executable: "<<outfile<<"\n";
    if(mode=="run"||mode=="runhex"){
        std::cout.flush();std::cerr<<"[kaeya] running "<<outfile<<"\n";
        return process::run({fs::absolute(outfile).string()});
    }
    return 0;
}
} // namespace kya
int main(int argc,char** argv){
    try{return kya::execute(argc,argv);}catch(const std::exception& e){std::cerr<<"Kaeya error: "<<e.what()<<"\n";return 1;}
}
