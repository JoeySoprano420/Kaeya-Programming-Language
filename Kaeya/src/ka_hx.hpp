#pragma once
// KA-HX/0.2: independently represented, typed SSA control-flow IR.
// The bootstrap lowering adapter accepts LLVM-shaped operations; the optimizer,
// verification, control-flow graph and textual KA-HX format are owned by Kaeya.
#include <algorithm>
#include <bit>
#include <cctype>
#include <limits>
#include <iterator>
#include <cstdint>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kya::hx {
enum class Type : unsigned char { Void, I1, I32, I64, F64, Ptr, Tagged, Unknown };
inline std::string name(Type t){switch(t){case Type::Void:return "void";case Type::I1:return "i1";
 case Type::I32:return "i32";case Type::I64:return "i64";case Type::F64:return "f64";
 case Type::Ptr:return "ptr";case Type::Tagged:return "tagged";default:return "unknown";}}
inline Type type_of(std::string_view t){if(!t.empty()&&t.back()==',')t.remove_suffix(1);if(t=="i1")return Type::I1;if(t=="i32")return Type::I32;
 if(t=="i64")return Type::I64;if(t=="double")return Type::F64;
 if(t=="ptr")return Type::Ptr;if(t=="%Val")return Type::Tagged;
 if(t=="void")return Type::Void;return Type::Unknown;}
inline std::string trim(std::string s){auto a=s.find_first_not_of(" \t\r\n");if(a==std::string::npos)return "";
 auto b=s.find_last_not_of(" \t\r\n");return s.substr(a,b-a+1);}
inline std::vector<std::string> registers(const std::string& s){
 std::vector<std::string> v;for(size_t i=0;i<s.size();++i){if(s[i]!='%')continue;
 size_t j=i+1;while(j<s.size()&&(std::isalnum((unsigned char)s[j])||s[j]=='_'||s[j]=='.'))++j;
 if(j>i+1&&s.substr(i,j-i)!="%Val")v.push_back(s.substr(i,j-i));i=j-1;}
 return v;
}
// Literal-token substitution, never substring replacement (%v1 must not match %v10).
inline std::string substitute(std::string s,const std::map<std::string,std::string>& replacements){
 if(replacements.empty())return s;std::string r;
 for(size_t i=0;i<s.size();){if(s[i]=='%'){
 size_t j=i+1;while(j<s.size()&&(std::isalnum((unsigned char)s[j])||s[j]=='_'||s[j]=='.'))++j;
 auto it=replacements.find(s.substr(i,j-i));if(it!=replacements.end()){r+=it->second;i=j;continue;}}
 r+=s[i++];}return r;
}
inline std::string opcode(const std::string& rhs){auto p=rhs.find(' ');return rhs.substr(0,p);}
inline Type result_type(const std::string& rhs){
 auto op=opcode(rhs);if(op=="alloca"||op=="getelementptr")return Type::Ptr;
 if(op=="icmp"||op=="fcmp")return Type::I1;
 if(op=="insertvalue")return Type::Tagged;
 if(op=="extractvalue")return Type::I64;
 if(op=="and"||op=="xor")return Type::I1;
 if(op=="call"){
   auto q=rhs.substr(5);if(q.rfind("fast ",0)==0)q=q.substr(5);
   return type_of(q.substr(0,q.find(' ')));
 }
 if(op=="load"||op=="phi"||op=="select")return type_of(rhs.substr(op.size()+1,rhs.find(' ',op.size()+1)-(op.size()+1)));
 if(op=="sitofp"||op=="fptosi"||op=="trunc"||op=="sext"||op=="zext"||op=="bitcast"||op=="ptrtoint"||op=="inttoptr"){
   auto at=rhs.rfind(" to ");if(at!=std::string::npos)return type_of(trim(rhs.substr(at+4)));
 }
 if(op=="fneg"||op=="fadd"||op=="fsub"||op=="fmul"||op=="fdiv")return Type::F64;
 if(op=="add"||op=="sub"||op=="mul"||op=="sdiv"||op=="srem"){
   return rhs.find(" i32 ")!=std::string::npos?Type::I32:Type::I64;
 }
 return Type::Unknown;
}
inline bool pure(std::string_view op){static const std::set<std::string> p={"add","sub","mul","sdiv","srem","and","xor", "fadd","fsub","fmul","fdiv","fneg","icmp","fcmp","phi", "select","sext","zext","trunc","sitofp","fptosi","bitcast","ptrtoint","inttoptr","getelementptr","insertvalue","extractvalue"};return p.contains(std::string(op));}
inline unsigned opcode_id(std::string_view op){
 static const std::map<std::string,unsigned> ids={{"alloca",0x10},{"load",0x11},{"store",0x12},
 {"add",0x20},{"sub",0x21},{"mul",0x22},{"sdiv",0x23},{"srem",0x24},
 {"fadd",0x25},{"fsub",0x26},{"fmul",0x27},{"fdiv",0x28},
 {"icmp",0x30},{"fcmp",0x31},{"phi",0x32},{"select",0x33},
 {"call",0x50},{"br",0x60},{"ret",0x61},{"unreachable",0x62},
 {"insertvalue",0x70},{"getelementptr",0x71}};
 auto it=ids.find(std::string(op));return it==ids.end()?0x7f:it->second;
}
struct Inst{
 std::string def, rhs, op;
 Type type=Type::Void;
 bool terminal=false;
 std::vector<std::string> uses;
 explicit Inst(std::string code){code=trim(code);auto pos=code.find(" = ");
  if(pos!=std::string::npos&&code[0]=='%'){def=code.substr(0,pos);rhs=code.substr(pos+3);}
  else rhs=code;
  op=opcode(rhs);terminal=op=="br"||op=="ret"||op=="unreachable";
  type=def.empty()?Type::Void:result_type(rhs);
  if(!def.empty()&&type==Type::Unknown)throw std::runtime_error("KA-HX unknown SSA type in: "+code);
  uses=registers(rhs);
 }
 std::string llvm()const{return def.empty()?rhs:def+" = "+rhs;}
 void rewrite(const std::map<std::string,std::string>& replacements){rhs=substitute(rhs,replacements);uses=registers(rhs);}
};
struct Block{std::string label;std::vector<Inst> code;std::vector<std::string> preds,succs;};
struct Function{
 std::string symbol,llvm_header;
 std::map<std::string,Type> parameters;
 std::vector<Block> blocks;
 Block& block(std::string label){blocks.push_back({std::move(label),{},{},{}});return blocks.back();}
 static std::vector<std::pair<std::string,std::string>> phi_edges(const std::string& s){
   std::vector<std::pair<std::string,std::string>> edges;
   static const std::regex edge(R"(\[\s*([^,\]]+)\s*,\s*(%[\w.]+)\s*\])");
   for(auto it=std::sregex_iterator(s.begin(),s.end(),edge);it!=std::sregex_iterator();++it)
     edges.emplace_back(trim((*it)[1]),(*it)[2].str().substr(1));
   return edges;
 }
 void connect(){
   std::map<std::string,size_t> labels;
   for(size_t i=0;i<blocks.size();++i){if(!labels.emplace(blocks[i].label,i).second)throw std::runtime_error("KA-HX duplicate block: "+blocks[i].label);
     blocks[i].preds.clear();blocks[i].succs.clear();}
   static const std::regex edge(R"(label\s+%([\w.]+))");
   for(auto& b:blocks){if(b.code.empty()||!b.code.back().terminal)throw std::runtime_error("KA-HX missing terminator in "+symbol+":"+b.label);
     const auto& last=b.code.back();if(last.op!="br")continue;
     for(auto it=std::sregex_iterator(last.rhs.begin(),last.rhs.end(),edge);it!=std::sregex_iterator();++it){
       std::string dest=(*it)[1];if(!labels.contains(dest))throw std::runtime_error("KA-HX unknown branch target: "+dest);
       b.succs.push_back(dest);blocks[labels.at(dest)].preds.push_back(b.label);
     }
   }
 }
 void verify(){
   if(blocks.empty()||blocks[0].label!="entry")throw std::runtime_error("KA-HX function must start at entry");
   connect();std::map<std::string,std::pair<size_t,size_t>> defs;
   for(auto& [p,t]:parameters)defs[p]={blocks.size(),0};
   for(size_t bi=0;bi<blocks.size();++bi){bool nonphi=false;
     for(size_t ii=0;ii<blocks[bi].code.size();++ii){const auto& i=blocks[bi].code[ii];
       if(i.terminal&&ii+1!=blocks[bi].code.size())throw std::runtime_error("KA-HX instruction after terminator");
       if(i.op=="phi"&&nonphi)throw std::runtime_error("KA-HX phi must precede non-phi operations");
       if(i.op!="phi")nonphi=true;
       if(!i.def.empty()&&!defs.emplace(i.def,std::pair{bi,ii}).second)throw std::runtime_error("KA-HX SSA redefinition: "+i.def);
     }
   }
   // Dominance is calculated over reachable blocks; unreachable blocks are kept
   // until normal LLVM CFG cleanup and checked for local use/def integrity.
   std::set<size_t> reach{0};bool changed=true;
   while(changed){changed=false;for(size_t a=0;a<blocks.size();++a)if(reach.contains(a))for(const auto& d:blocks[a].succs)
     for(size_t b=0;b<blocks.size();++b)if(blocks[b].label==d)changed|=reach.insert(b).second;}
   std::map<std::string,size_t> labels;for(size_t i=0;i<blocks.size();++i)labels[blocks[i].label]=i;
   std::vector<std::set<size_t>> dom(blocks.size());for(size_t i=0;i<blocks.size();++i)
     if(i==0)dom[i]={0};else if(reach.contains(i))dom[i]=reach;else dom[i]={i};
   changed=true;while(changed){changed=false;for(size_t b=1;b<blocks.size();++b)if(reach.contains(b)){
     std::set<size_t> next;bool first=true;
     for(const auto& pred:blocks[b].preds){size_t a=labels.at(pred);if(!reach.contains(a))continue;
       if(first){next=dom[a];first=false;}else{std::set<size_t> both;
         std::set_intersection(next.begin(),next.end(),dom[a].begin(),dom[a].end(),std::inserter(both,both.begin()));next=std::move(both);}}
     next.insert(b);if(next!=dom[b]){dom[b]=std::move(next);changed=true;}
   }}
   // The SSA map is type-addressable independently of the LLVM printer.
   std::map<std::string,Type> registerTypes=parameters;
   for(const auto& b:blocks)for(const auto& inst:b.code)
     if(!inst.def.empty())registerTypes[inst.def]=inst.type;
   const auto typedValue=[&](std::string_view token,Type expected,const std::string& context){
     if(token.empty()||token[0]!='%')return;
     auto it=registerTypes.find(std::string(token));
     if(it==registerTypes.end())return; // handled by use-before-def check
     if(expected!=Type::Unknown&&it->second!=expected)
       throw std::runtime_error("KA-HX "+context+": expected "+name(expected)+" but found "+name(it->second));
   };
   const auto headerTypeBegin=llvm_header.find("define ");
   Type functionReturn=Type::Unknown;
   if(headerTypeBegin!=std::string::npos){
     const auto start=headerTypeBegin+7,end=llvm_header.find(' ',start);
     functionReturn=type_of(llvm_header.substr(start,end-start));
   }
   static const std::regex storeOperands(R"(^store\s+(i1|i32|i64|double|ptr|%Val)\s+([^,]+),\s+ptr\s+(%[\w.]+))");
   static const std::regex loadPointer(R"(^load\s+(?:i1|i32|i64|double|ptr|%Val),\s+ptr\s+(%[\w.]+))");
   for(const auto& b:blocks)for(const auto& ins:b.code){
     std::smatch operandMatch;
     if(ins.op=="store"&&std::regex_search(ins.rhs,operandMatch,storeOperands)){
       typedValue(trim(operandMatch[2]),type_of(operandMatch[1].str()),"store value");
       typedValue(operandMatch[3].str(),Type::Ptr,"store destination");
     }
     if(ins.op=="load"&&std::regex_search(ins.rhs,operandMatch,loadPointer))
       typedValue(operandMatch[1].str(),Type::Ptr,"load pointer");
     if(ins.op=="ret"){
       const auto code=trim(ins.rhs.substr(4));
       const auto space=code.find(' ');
       const auto valueType=type_of(code.substr(0,space));
       if(valueType!=functionReturn)throw std::runtime_error("KA-HX return type mismatch: "+symbol);
       if(space!=std::string::npos)typedValue(trim(code.substr(space+1)),valueType,"return operand");
     }
     if(ins.op=="br"&&ins.rhs.rfind("br i1 ",0)==0){
       const size_t start=6;const auto end=ins.rhs.find(',',start);
       typedValue(ins.rhs.substr(start,end-start),Type::I1,"conditional branch");
     }
     if(ins.op=="phi")for(const auto& [value,predecessor]:phi_edges(ins.rhs))
       typedValue(value,ins.type,"phi incoming");
     if(ins.op=="add"||ins.op=="sub"||ins.op=="mul"||ins.op=="sdiv"||ins.op=="srem"||
        ins.op=="fadd"||ins.op=="fsub"||ins.op=="fmul"||ins.op=="fdiv"){
       auto rr=ins.rhs;size_t at=rr.find(" i64 ");Type ty=Type::I64;
       if(at==std::string::npos){at=rr.find(" i32 ");ty=Type::I32;}
       if(at==std::string::npos){at=rr.find(" double ");ty=Type::F64;}
       if(at!=std::string::npos)for(const auto& use:registers(rr.substr(at+1)))typedValue(use,ty,"arithmetic operand");
     }
   }
   auto checkuse=[&](const std::string& reg,size_t atblock,size_t atinst){
     if(reg=="%Val")return;
     auto it=defs.find(reg);if(it==defs.end())throw std::runtime_error("KA-HX undefined SSA value "+reg+" in "+symbol);
     auto [defblock,definst]=it->second;
     if(defblock==blocks.size())return;
     if(defblock==atblock){if(definst>=atinst)throw std::runtime_error("KA-HX use before definition: "+reg);}
     else if(reach.contains(atblock)&&!dom[atblock].contains(defblock))throw std::runtime_error("KA-HX non-dominating SSA use: "+reg);
   };
   for(size_t bi=0;bi<blocks.size();++bi)for(size_t ii=0;ii<blocks[bi].code.size();++ii){const auto& i=blocks[bi].code[ii];
     if(i.op=="phi"){
       auto edges=phi_edges(i.rhs);std::multiset<std::string> expected(blocks[bi].preds.begin(),blocks[bi].preds.end()),actual;
       for(const auto& [v,p]:edges){actual.insert(p);if(v.starts_with('%'))checkuse(v,labels.at(p),blocks[labels.at(p)].code.size());}
       if(actual!=expected)throw std::runtime_error("KA-HX phi predecessor mismatch at "+blocks[bi].label);
     }else{
       auto uses=i.uses;
       if(i.op=="br"){
         static const std::regex target(R"(label\s+%[\w.]+)");auto cleaned=std::regex_replace(i.rhs,target,"label BLOCK");uses=registers(cleaned);
       }
       for(const auto& use:uses)checkuse(use,bi,ii);
     }
   }
 }
 static bool fold_int(const std::string& rhs,std::string& result){
   static const std::regex pattern(R"(^(add|sub|mul)\s+(?:nsw\s+)?(i32|i64)\s+(-?[0-9]+),\s*(-?[0-9]+)$)");
   std::smatch m;if(!std::regex_match(rhs,m,pattern))return false;
   try{
     const auto a=std::stoll(m[3]),b=std::stoll(m[4]);
     const std::uint64_t x=std::bit_cast<std::uint64_t>(static_cast<std::int64_t>(a));
     const std::uint64_t y=std::bit_cast<std::uint64_t>(static_cast<std::int64_t>(b));
     std::uint64_t r=0;
     if(m[1]=="add"){
       r=x+y;
       if(((~(x^y))&(x^r))>>63)return false;
     }else if(m[1]=="sub"){
       r=x-y;
       if(((x^y)&(x^r))>>63)return false;
     }else{
       const auto absval=[](std::uint64_t bits){return (bits>>63)?(std::uint64_t(0)-bits):bits;};
       const auto ax=absval(x),by=absval(y);
       const bool negative=((x^y)>>63)!=0;
       const auto limit=negative?(std::uint64_t(1)<<63):static_cast<std::uint64_t>(INT64_MAX);
       if(by&&ax>limit/by)return false;
       r=ax*by;
       if(negative)r=std::uint64_t(0)-r;
     }
     const auto signedValue=std::bit_cast<std::int64_t>(r);
     if(m[2]=="i32"&&(signedValue<INT32_MIN||signedValue>INT32_MAX))return false;
     result=std::to_string(signedValue);return true;
   }catch(...){return false;}
 }
 void optimize(){
   // Global constant propagation is safe here because only constant expressions
   // (independent of memory and control flow) are folded.
   std::map<std::string,std::string> constants;
   for(int round=0;round<8;++round){bool progress=false;
     for(auto& b:blocks){std::vector<Inst> next;
       for(auto inst:b.code){inst.rewrite(constants);
         std::string value;
         if(!inst.def.empty()&&fold_int(inst.rhs,value)){
           constants[inst.def]=value;progress=true;continue;
         }
         next.push_back(std::move(inst));
       }b.code=std::move(next);
     }
     if(!progress)break;
   }
   if(!constants.empty())for(auto& b:blocks)for(auto& i:b.code)i.rewrite(constants);
   // SSA-local, effect-safe CSE and iterative DCE. Calls, stores, loads,
   // allocation, and terminators are NEVER removed or reordered here.
   for(auto& b:blocks){std::map<std::string,std::string> seen,repl;
     std::vector<Inst> next;
     for(auto inst:b.code){inst.rewrite(repl);
       if(!inst.def.empty()&&pure(inst.op)&&inst.op!="phi"){
         if(auto it=seen.find(inst.rhs);it!=seen.end()){repl[inst.def]=it->second;continue;}
         seen[inst.rhs]=inst.def;
       }
       next.push_back(std::move(inst));
     }b.code=std::move(next);
     for(auto& other:blocks)if(&other!=&b)for(auto& i:other.code)i.rewrite(repl);
   }
   bool changed=true;while(changed){changed=false;
     std::map<std::string,size_t> used;
     for(const auto& b:blocks)for(const auto& i:b.code){auto s=i.rhs;
       if(i.op=="br"){static const std::regex target(R"(label\s+%[\w.]+)");s=std::regex_replace(s,target,"label BLOCK");}
       if(i.op=="phi"){
         for(const auto& [value,label]:phi_edges(s))if(value.starts_with('%'))++used[value];
       }else for(const auto& r:registers(s))++used[r];
     }
     for(auto& b:blocks){const auto prior=b.code.size();b.code.erase(std::remove_if(b.code.begin(),b.code.end(),[&](const Inst& i){return !i.def.empty()&&pure(i.op)&&!used.contains(i.def);}),b.code.end());changed|=prior!=b.code.size();}
   }
 }
 std::string llvm()const{std::ostringstream out;out<<llvm_header<<"\n";
   for(const auto& b:blocks){out<<b.label<<":\n";for(const auto& i:b.code)out<<"  "<<i.llvm()<<"\n";}out<<"}\n\n";return out.str();}
 std::string text()const{std::ostringstream out;out<<"fn 0x40 "<<symbol<<" :ssa\n";
   for(const auto& b:blocks){out<<"  block "<<b.label<<" preds=[";for(size_t j=0;j<b.preds.size();++j){if(j)out<<",";out<<b.preds[j];}
     out<<"] succs=[";for(size_t j=0;j<b.succs.size();++j){if(j)out<<",";out<<b.succs[j];}out<<"]\n";
     for(const auto& i:b.code){std::ostringstream code;code<<std::hex<<opcode_id(i.op);auto h=code.str();
       out<<"    0x"<<std::string(h.size()==1?"0":"")<<h<<" "<<(i.def.empty()?"_":i.def)<<":"<<name(i.type)<<" "<<i.rhs<<"\n";}
   }return out.str();}
};
struct Module{
 std::vector<Function> functions;
 void verify(){for(auto& f:functions)f.verify();}
 void optimize(){for(auto& f:functions){f.verify();f.optimize();f.verify();}}
 std::string dump()const{std::string s="# KA-HX/0.2 typed SSA IR (codegen-independent CFG, SSA and passes)\n";
  for(const auto& f:functions)s+=f.text();return s;}
};
} // namespace kya::hx
