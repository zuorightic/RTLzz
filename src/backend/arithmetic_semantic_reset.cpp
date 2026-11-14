#include "backend/arithmetic_semantic_reset.hpp"
#include <tuple>
#include <llvm/ADT/APInt.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>

namespace pred::beir::arithmetic {
namespace {
using O = llvm::json::Object;
using A = llvm::json::Array;
using F = NumericalFeatures;
const O& object(const O& o, const char* name) {
    auto p = o.getObject(name);
    if (!p) throw std::runtime_error("flow structure object required");
    return *p;
}
double number(const llvm::json::Value& raw) {
    auto p = raw.getAsNumber();
    if (!p || !std::isfinite(*p)) throw std::runtime_error("finite flow structure number required");
    return *p;
}
int integer(const O& o, const char* name) {
    auto p = o.getInteger(name);
    if (!p) throw std::runtime_error("flow structure integer required");
    return int(*p);
}
std::string string(const O& o, const char* name) {
    auto p = o.getString(name);
    if (!p) throw std::runtime_error("flow structure string required");
    return p->str();
}
F features(const O& o) {
    F f;
    for (const auto& [name, value] : o) f[name.str()] = number(value);
    return f;
}
O json(const F& f) {
    O o;
    for (const auto& [name, value] : f) o[name] = value;
    return o;
}
void supported(const O& s, const F& f, double T) {
    if (s.getString("version")!="numerical-structural-support-v2-distinct-geometry") throw std::runtime_error("support identity");
    auto interval=s.getArray("target_interval_ps"), names=s.getArray("features"), bounds=s.getArray("bounds"), scales=s.getArray("scales"), anchors=s.getArray("anchors");
    if (!interval||interval->size()!=2||!names||!bounds||!scales||!anchors||names->size()!=bounds->size()||names->size()!=scales->size()) throw std::runtime_error("support dimensions");
    if (T<number((*interval)[0])||T>number((*interval)[1])) throw std::runtime_error("outside continuous target interval");
    std::vector<double> q;
    for (unsigned i=0;i<names->size();++i) {
        auto n=(*names)[i].getAsString(); auto range=(*bounds)[i].getAsArray();
        if (!n||!range||range->size()!=2) throw std::runtime_error("support feature");
        double v=f.at(n->str());
        if (v<number((*range)[0])-1e-9||v>number((*range)[1])+1e-9) throw std::runtime_error("outside structural range "+n->str());
        q.push_back(v);
    }
    std::vector<double> distances; std::set<std::vector<double>> distinct;
    for (const auto& raw : *anchors) {
        auto a=raw.getAsArray(); if (!a||a->size()!=q.size()) throw std::runtime_error("support anchor dimensions");
        double sum=0; std::vector<double> v;
        for (unsigned i=0;i<q.size();++i) {double x=number((*a)[i]),scale=number((*scales)[i]); if(scale<=0)throw std::runtime_error("support scale");v.push_back(x);sum+=std::pow((q[i]-x)/scale,2);}
        if (!distinct.insert(v).second) throw std::runtime_error("duplicate support anchor");
        distances.push_back(std::sqrt(sum));
    }
    auto k=s.getInteger("k"); auto radius=s.getNumber("radius");
    if (!k||*k<1||std::size_t(*k)>distances.size()||!radius) throw std::runtime_error("support neighborhood dimensions");
    std::sort(distances.begin(),distances.end());
    if (distances[*k-1]>*radius+1e-9) throw std::runtime_error("outside structural neighborhood");
}
F moments(const std::vector<int>& loads) {
    double mass=0,square=0,excess=0,shared=0,drivers=0;
    for(int n:loads)if(n>0){mass+=n;square+=double(n)*n;excess+=std::max(0,n-4);shared+=n>1;++drivers;}
    return {{"log2_mass",std::log2(mass+1.)},{"log2_concentration",std::log2(1.+square/std::max(1.,mass))},
        {"log2_effective_drivers",std::log2(1.+mass*mass/std::max(1.,square))},{"log2_repair_excess",std::log2(1.+excess)},
        {"shared_fraction",shared/std::max(1.,drivers)}};
}
struct Circuit {
    struct Node { int kind=-1, a=0, b=0; };
    std::vector<Node> nodes = std::vector<Node>(2);
    std::map<std::tuple<int,int,int>,int> intern;
    int leaf() { int n=nodes.size(); nodes.push_back({}); return n; }
    int gate(int kind,int a,int b=0) {
        if (kind==3) {
            if (a<2) return 1-a;
            if (nodes[a].kind==3) return nodes[a].a;
        } else if (kind==0) {
            if (!a||!b) return 0;
            if (a==1) return b;
            if (b==1||a==b) return a;
        } else if (kind==1) {
            if (a==1||b==1) return 1;
            if (!a) return b;
            if (!b||a==b) return a;
        } else if (kind==2) {
            if (!a) return b;
            if (!b) return a;
            if (a==b) return 0;
            if (a==1) return gate(3,b);
            if (b==1) return gate(3,a);
        } else throw std::runtime_error("unknown Boolean gate");
        if (kind!=3&&a>b) std::swap(a,b);
        auto key=std::make_tuple(kind,a,b);
        auto it=intern.find(key);
        if (it!=intern.end()) return it->second;
        int n=nodes.size(); nodes.push_back({kind,a,b}); intern[key]=n; return n;
    }
    std::pair<std::vector<int>,std::vector<int>> prefix(const std::vector<int>& a,
            const std::vector<int>& b,int carry=0) {
        if (a.empty()||a.size()!=b.size()) throw std::runtime_error("prefix dimensions");
        int w=a.size(); std::vector<int> p(w),g(w),sum(w);
        for (int i=0;i<w;++i) p[i]=gate(2,a[i],b[i]);
        auto original=p;
        for (int i=0;i<w;++i) g[i]=gate(0,a[i],b[i]);
        g[0]=gate(1,g[0],gate(0,p[0],carry));
        for (int step=1;step<w;step*=2)
            for (int j=w-1;j>=step;--j) {
                g[j]=gate(1,g[j],gate(0,p[j],g[j-step]));
                p[j]=gate(0,p[j],p[j-step]);
            }
        for (int i=0;i<w;++i) sum[i]=gate(2,original[i],i?g[i-1]:carry);
        return {sum,g};
    }
    std::pair<std::vector<int>,int> compress(std::vector<std::vector<int>> columns) {
        const int width=columns.size(); std::vector<std::vector<int>> summands;
        std::vector<int> packed;
        auto any=[&](){return std::any_of(columns.begin(),columns.end(),[](const auto& c){return !c.empty();});};
        while (any()) {
            std::vector<int> word(width);
            for (int i=0;i<width;++i) if (!columns[i].empty()) {
                word[i]=columns[i].front(); columns[i].erase(columns[i].begin());
            }
            summands.push_back(word);
            while (true) {
                int maximum=0,position=0;
                for (int i=0;i<width;++i) if (int(columns[i].size())>=maximum) {
                    maximum=columns[i].size(); position=i;
                }
                if (!maximum||position>4) break;
                int required=0;
                for (int i=0;i<=position;++i) if (int(columns[i].size())==maximum) required+=1<<i;
                if (required>std::max(int(summands.size())-1,0)-int(packed.size())) break;
                for (int i=0;i<=position;++i) if (int(columns[i].size())==maximum) {
                    packed.insert(packed.end(),1<<i,columns[i].front()); columns[i].erase(columns[i].begin());
                }
            }
        }
        int rounds=0;
        auto pop=[&](){if(packed.empty())return 0;int n=packed.back();packed.pop_back();return n;};
        while (summands.size()>2) {
            std::vector<std::vector<int>> following;
            for (unsigned i=0;i<summands.size();i+=3) {
                if (i+2>=summands.size()) {
                    for (unsigned j=i;j<summands.size();++j) following.push_back(summands[j]);
                    break;
                }
                std::vector<int> sums(width),carries(width);
                for (int j=0;j<width;++j) {
                    int a=summands[i][j],b=summands[i+1][j],c=summands[i+2][j],p=gate(2,a,b);
                    sums[j]=gate(2,p,c); carries[j]=gate(1,gate(0,a,b),gate(0,p,c));
                }
                carries.pop_back(); carries.insert(carries.begin(),pop());
                following.push_back(sums); following.push_back(carries);
            }
            summands=std::move(following); ++rounds;
        }
        std::vector<int> outputs(width);
        if (summands.size()==1) outputs=summands[0];
        else if (summands.size()==2) outputs=prefix(summands[0],summands[1],pop()).first;
        if (!packed.empty()) throw std::runtime_error("unconsumed compressor carry");
        return {outputs,rounds};
    }
    F spans(const std::vector<int>& outputs) const {
        std::set<int> live;auto pending=outputs;
        while(!pending.empty()){int n=pending.back();pending.pop_back();if(n<2||nodes[n].kind<0||!live.insert(n).second)continue;
            pending.push_back(nodes[n].a);if(nodes[n].kind!=3)pending.push_back(nodes[n].b);}
        std::map<int,std::pair<int,int>> ranges;std::map<int,int> cuts;double mass=0,local=0,count=0;
        for(const auto& [n,col]:leaf_columns)ranges[n]={col,col};
        for(int n:live){const auto& node=nodes[n];std::vector<std::pair<int,int>> children;
            if(ranges.count(node.a))children.push_back(ranges.at(node.a));if(node.kind!=3&&ranges.count(node.b))children.push_back(ranges.at(node.b));
            if(children.empty())continue;int lo=children[0].first,hi=children[0].second;
            for(auto [a,b]:children){lo=std::min(lo,a);hi=std::max(hi,b);}ranges[n]={lo,hi};mass+=hi-lo;local+=lo==hi;++count;++cuts[lo];--cuts[hi];}
        int active=0,peak=0;for(auto [_,delta]:cuts){active+=delta;peak=std::max(peak,active);}
        return {{"log2_total_span",std::log2(1.+mass)},{"log2_peak_cut",std::log2(1.+peak)},{"local_fraction",local/std::max(1.,count)}};
    }
    std::map<int,int> leaf_columns;
    int dataLeaf(int column){int n=leaf();leaf_columns[n]=column;return n;}

};
double price(const O& entry,const F& f) {
 double value=centeredResponse(object(entry,"function"),f);
 if(auto ref=entry.getString("reference"))value*=f.at(ref->str());
 if(!std::isfinite(value)||value<=0)throw std::runtime_error("nonpositive load-pressure price");return value;
}
}
F semanticResetOperatorFeatures(const O& query) {
    F f=semanticFanoutOperatorFeatures(query);const auto& s=object(object(query,"local_context"),"producer");Circuit c;
    int w=integer(s,"arithmetic_width"),lo=integer(s,"result_lo"),bits=integer(s,"value_width");auto op=string(s,"operation"),status=string(s,"status"),ctrl=string(s,"carry");
    auto mask=[&](const std::string& name){auto raw=string(s,name.c_str());llvm::StringRef value(raw);if(value.starts_with("0x")||value.starts_with("0X"))value=value.drop_front(2);return llvm::APInt(8193,value,16);};
    auto operand=[&](const std::string& name){int width=integer(s,(name+"_width").c_str());auto zero=mask(name+"_zero_hex"),one=mask(name+"_one_hex");std::vector<int> out;
        for(int i=0;i<w;++i){bool needed=op=="mux"?(i>=lo&&i<lo+bits):i<(status=="none"?lo+bits:w);out.push_back(i>=width||zero[i]?0:one[i]?1:needed?c.dataLeaf(i):0);}return out;};
    auto a=operand("lhs"),b=operand("rhs");int control=ctrl=="dynamic"?c.leaf():int(ctrl=="one"),flag=0;std::vector<int> native;
    if(op=="add"||op=="adc"||op=="sub"||op=="sbb") {
        bool subtract=op=="sub"||op=="sbb";if(subtract){for(auto& bit:b)bit=c.gate(3,bit);control=c.gate(3,control);}
        auto sum=c.prefix(a,b,control);native=sum.first;flag=subtract?c.gate(3,sum.second.back()):sum.second.back();
    } else if(op=="mux") for(int i=0;i<w;++i)native.push_back(c.gate(1,c.gate(0,c.gate(3,control),a[i]),c.gate(0,control,b[i])));
    else throw std::runtime_error("flow-structure operator scope");
    std::vector<int> outputs(native.begin()+lo,native.begin()+lo+bits);if(status!="none")outputs.push_back(flag);F work=c.spans(outputs);
    for(const auto& [k,v]:work)f["cone_"+k]=v;
    f["cone_cut_pressure"]=work.at("log2_peak_cut")*f.at("clock_pressure");return f;
}
O semanticResetReductionFeatures(const O& query) {
    O result=semanticFanoutReductionFeatures(query);int width=integer(query,"output_bits");auto terms=query.getArray("terms");
    auto graph=[&](bool serial){Circuit c;std::vector<std::vector<int>> vectors;
        for(const auto& raw:*terms){auto term=raw.getAsArray();if(!term)throw std::runtime_error("term required");std::vector<int> v(width);for(const auto& b:*term){auto t=b.getAsArray();v.at(int(*(*t)[2].getAsInteger()))=c.dataLeaf(int(*(*t)[2].getAsInteger()));}vectors.push_back(v);}
        int rounds=0;std::vector<int> outputs;
        if(serial){outputs=vectors.at(0);for(unsigned i=1;i<vectors.size();++i)outputs=c.prefix(outputs,vectors[i]).first;}
        else {std::vector<std::vector<int>> columns(width);for(int col=0;col<width;++col)for(const auto& v:vectors)if(v[col])columns[col].push_back(v[col]);auto p=c.compress(columns);outputs=std::move(p.first);rounds=p.second;}
        return std::make_pair(c.spans(outputs),rounds);};
    F extra;for(bool serial:{false,true})for(const auto& [k,v]:graph(serial).first)extra[std::string("cone_")+(serial?"serial_":"fused_")+k]=v;
    extra["cone_serial_cut_gap"]=extra.at("cone_serial_log2_peak_cut")-extra.at("cone_fused_log2_peak_cut");
    extra["cone_cut_pressure"]=extra.at("cone_fused_log2_peak_cut")**object(result,"intensive").getNumber("clock_pressure");
    for(const char* name:{"intensive","area","delay"})for(const auto& [k,v]:extra)(*result.getObject(name))[k]=v;
    return result;
}

namespace {
const A& array(const O& o,const char* name){auto p=o.getArray(name);if(!p)throw std::runtime_error("explicit reset semantics array required");return *p;}
std::vector<int> bitVector(const llvm::json::Value& raw,std::size_t width){auto a=raw.getAsArray();if(!a||a->size()!=width)throw std::runtime_error("explicit reset/polarity bits required");std::vector<int> out;for(const auto& v:*a){auto n=v.getAsInteger();if(!n||(*n!=0&&*n!=1))throw std::runtime_error("explicit reset/polarity bits required");out.push_back(int(*n));}return out;}
struct ResetWord{std::vector<int> reset,invert;int start,end;bool external;};
struct ResetData{std::vector<std::vector<int>> roots;std::vector<ResetWord> words;std::vector<int> rootbits;std::vector<std::vector<int>> sinks;};
ResetData semantics(const O& query){
    const auto& meta=object(query,"reset_semantics");if(meta.getString("version")!="retained-affine-state-semantics-v1")throw std::runtime_error("explicit retained affine reset semantics required");
    const auto& roots=array(meta,"input_bits");const auto& words=array(meta,"words");const auto& widths=array(query,"input_widths");const auto& stages=array(query,"stage_words");const auto& all_sinks=array(query,"input_sink_inputs");
    if(roots.size()!=widths.size()||words.empty()||words.size()>4096)throw std::runtime_error("bounded reset semantics dimensions required");
    ResetData d;int ones=0;
    for(unsigned i=0;i<widths.size();++i){auto width=widths[i].getAsInteger();if(!width||*width<1||*width>4096)throw std::runtime_error("bounded reset input width required");auto b=bitVector(roots[i],*width);for(int n:b){ones+=n;d.rootbits.push_back(n);}d.roots.push_back(std::move(b));}
    if(ones!=integer(query,"input_reset_one_bits"))throw std::runtime_error("input reset count contradicts semantics");
    for(const auto& raw:all_sinks){auto a=raw.getAsArray();if(!a||a->empty()||a->size()>2)throw std::runtime_error("affine adapter requires one or two distinct input roots");std::vector<int> sink;for(const auto& v:*a){auto n=v.getAsInteger();if(!n||*n<0||std::size_t(*n)>=d.rootbits.size())throw std::runtime_error("affine input outside root bits");sink.push_back(int(*n));}if(sink.size()==2&&sink[0]==sink[1])throw std::runtime_error("affine duplicate input roots");d.sinks.push_back(sink);}
    unsigned offset=0;int external=0;
    for(const auto& raw:words){auto w=raw.getAsObject();if(!w)throw std::runtime_error("reset word required");const auto& reset=array(*w,"reset_bits");if(reset.empty()||reset.size()>4096)throw std::runtime_error("bounded retained word required");auto rb=bitVector(*w->get("reset_bits"),reset.size());auto invertRaw=w->get("invert_bits");if(!invertRaw)throw std::runtime_error("explicit reset/polarity bits required");auto inv=bitVector(*invertRaw,reset.size());int start=integer(*w,"start"),end=integer(*w,"end");auto ext=w->getBoolean("external");if(!ext||start<1||start>end||std::size_t(end)>stages.size()||(*ext&&std::size_t(end)!=stages.size()))throw std::runtime_error("reset word lifetime/external contract differs");
        for(unsigned bit=0;bit<rb.size();++bit){if(offset+bit>=d.sinks.size())throw std::runtime_error("reset adapter sink dimensions differ");int parity=inv[bit];for(int n:d.sinks[offset+bit])parity^=d.rootbits[n];if(parity!=rb[bit])throw std::runtime_error("reset and affine birth polarity disagree");}
        offset+=rb.size();external+=*ext?rb.size():0;d.words.push_back({std::move(rb),std::move(inv),start,end,*ext});}
    if(offset!=d.sinks.size()||external!=integer(query,"external_bits"))throw std::runtime_error("reset adapter/external dimensions differ");
    const auto& resets=array(query,"stage_reset_one_bits");if(resets.size()!=stages.size())throw std::runtime_error("reset stage dimensions differ");
    for(unsigned i=0;i<stages.size();++i){auto values=stages[i].getAsArray();if(!values)throw std::runtime_error("reset stage words required");unsigned j=0;int count=0;for(const auto& w:d.words)if(w.start<=int(i+1)&&int(i+1)<=w.end){if(j>=values->size()||(*values)[j].getAsInteger()!=std::int64_t(w.reset.size()))throw std::runtime_error("retained reset semantics contradict stage projection");++j;for(int n:w.reset)count+=n;}if(j!=values->size()||resets[i].getAsInteger()!=count)throw std::runtime_error("retained reset semantics contradict stage projection");}
    return d;
}
double transitions(const std::vector<std::vector<int>>& groups){double n=0,total=0;for(const auto& g:groups)for(unsigned i=1;i<g.size();++i){++total;n+=g[i]!=g[i-1];}return n/std::max(1.,total);}
}
A semanticResetBaseStateFeatures(const O& query){
    A controls=rebufferContextStateFeatures(query);auto d=semantics(query);std::map<int,int> roots;std::map<std::vector<int>,int> pairs;std::set<std::pair<std::vector<int>,int>> polarized;std::vector<int> invert;std::vector<std::vector<int>> inverted;
    for(const auto& w:d.words){inverted.push_back(w.invert);invert.insert(invert.end(),w.invert.begin(),w.invert.end());}
    int count=0;for(auto sink:d.sinks){for(int n:sink)++roots[n];std::sort(sink.begin(),sink.end());++pairs[sink];polarized.insert({sink,invert[count++]});}
    std::vector<int> degrees;double mass=0,weighted=0,inv=0,opposite=0;for(const auto& [n,degree]:roots){degrees.push_back(degree);mass+=degree;weighted+=degree*d.rootbits[n];}for(int n:invert)inv+=n;
    for(const auto& [pair,_]:pairs)opposite+=polarized.count({pair,0})&&polarized.count({pair,1});
    F extra;for(const auto& [k,v]:moments(degrees))extra["input_"+k]=v;
    extra["input_pair_reuse_fraction"]=(double(d.sinks.size())-pairs.size())/std::max(1.,double(d.sinks.size()));
    F global{{"reset_root_weighted_fraction",weighted/std::max(1.,mass)},{"reset_root_transition_fraction",transitions(d.roots)},
        {"reset_birth_invert_fraction",inv/std::max(1.,double(invert.size()))},{"reset_birth_transition_fraction",transitions(inverted)},
        {"reset_polarized_unique_fraction",double(polarized.size())/std::max(1.,double(invert.size()))},{"reset_opposite_pair_fraction",opposite/std::max(1.,double(pairs.size()))}};
    for(auto& raw:controls){auto& q=*raw.getAsObject();auto& f=*q.getObject("features");int stage=integer(q,"stage");double native=*f.getNumber("branch_native"),reset=*f.getNumber("reset_has_one"),logt=*f.getNumber("log2_target");
        for(const auto& [k,v]:extra)f[k]=v;
        for(const char* name:{"input_log2_concentration","input_pair_reuse_fraction","input_log2_repair_excess"}){f[std::string("native_")+name]=native*extra.at(name);f[std::string("reset_")+name]=reset*extra.at(name);}
        f["input_concentration_log_T"]=extra.at("input_log2_concentration")*logt;f["native_input_concentration_log_T"]=native*extra.at("input_log2_concentration")*logt;
        std::vector<std::vector<int>> capture,source;if(q.getString("path_class")=="input_valid")capture=d.roots;
        else for(const auto& w:d.words)if(q.getString("path_class")=="external_valid"?w.external:(w.start<=stage+1&&stage+1<=w.end))capture.push_back(w.reset);
        if(!native)source=d.roots;else for(const auto& w:d.words)if(w.start<=stage&&stage<=w.end)source.push_back(w.reset);
        for(const auto& [k,v]:global)f[k]=v;f["reset_capture_transition_fraction"]=transitions(capture);f["reset_source_transition_fraction"]=transitions(source);
        for(const char* name:{"reset_root_weighted_fraction","reset_birth_invert_fraction","reset_capture_transition_fraction","reset_birth_transition_fraction"}){double v=*f.getNumber(name);f[std::string("native_")+name]=native*v;f[std::string(name)+"_log_T"]=v*logt;}
    }return controls;
}
A semanticResetStateFeatures(const O& query,const O& context){
    auto controls=semanticResetBaseStateFeatures(query);std::map<int,double> enable;
    for(const auto& raw:controls){const auto& q=*raw.getAsObject();if(q.getString("path_class")=="native_enable"){double value=centeredResponse(context,features(object(q,"features")));if(!std::isfinite(value)||value<=0)throw std::runtime_error("nonpositive predicted enable context");enable[integer(q,"stage")]=value;}}
    if(enable.empty())throw std::runtime_error("missing predicted enable context");double T=*query.getNumber("target_ps");
    for(auto& raw:controls){auto& q=*raw.getAsObject();auto& f=*q.getObject("features");double value=enable.at(std::min(integer(q,"stage"),enable.rbegin()->first));double p=std::log2(1.+value/T),r=(.25*std::max(0.,T-value)+.01*value)/T,native=*f.getNumber("branch_native"),reset=*f.getNumber("reset_has_one");
        f["enable_context_R_ps"]=value;f["predicted_enable_pressure"]=p;f["native_enable_pressure"]=native*p;f["reset_enable_pressure"]=reset*p;f["native_reset_enable_pressure"]=native*reset*p;f["predicted_enable_relaxation"]=r;f["native_enable_relaxation"]=native*r;
    }return controls;
}
O evaluateSemanticReset(const O& model,const std::string& kind,const O& query,bool diagnostic) {
 try {
  if(!diagnostic||model.getString("version")!="W345-semantic-reset-functions-v9"||model.getString("feature_version")!="semantic-reset-cone-features-v9")throw std::runtime_error("load-pressure successor requires explicit diagnostics and matching identity");
  const auto& models=object(model,"models");
  if(kind=="S") {
   const auto& m=object(models,"S");const auto& context=object(model,"context_function");
   if(!(context==object(object(object(m,"native_enable"),"functions"),"R")))throw std::runtime_error("enable price/context dependency differs");
   auto controls=semanticResetStateFeatures(query,context);const auto& domains=object(model,"state_support");
   if(domains.size()!=4||m.size()!=4)throw std::runtime_error("incomplete state classes/support");
   for(const char* name:{"native_valid","native_enable","input_valid","external_valid"})
    if(!domains.getObject(name)||!m.getObject(name))throw std::runtime_error("incomplete state classes/support");
   O paths;double T=*query.getNumber("target_ps"),log=std::log2(T/500.);
   for(const auto& [name,raw]:m){const auto& entry=*raw.getAsObject();auto coeff=object(entry,"reserve_function").getArray("coefficients");if(!coeff||coeff->size()!=2)throw std::runtime_error("reserve dimensions");double guard=number((*coeff)[0])+number((*coeff)[1])*log/(1.+log);if(!std::isfinite(guard)||guard<0)throw std::runtime_error("invalid reserve");
    A prices;double maximum=0;
    for(const auto& rawq:controls){const auto& q=*rawq.getAsObject();if(q.getString("path_class")!=name.str())continue;auto f=features(object(q,"features"));supported(object(domains,name.str().c_str()),f,T);long double value=0;
     for(const auto& [_,fn]:object(entry,"functions"))value+=centeredResponse(*fn.getAsObject(),f);
     if(!std::isfinite(double(value))||value<=0)throw std::runtime_error("nonpositive complete state response");maximum=std::max(maximum,double(value));prices.push_back(O{{"stage",integer(q,"stage")},{"control_source",string(q,"control_source")},{"required_ps",double(value)},{"guarded_required_ps",double(value)+guard}});
    }
    if(prices.empty())throw std::runtime_error("missing control source");paths[name]=O{{"required_ps",maximum},{"guarded_required_ps",maximum+guard},{"sources",std::move(prices)}};
   }
   return O{{"status","diagnostic_estimate"},{"paths",std::move(paths)},{"actual_arithmetic_S_qualified",false},{"price_qualification_granted",false}};
  }
  auto gate=evaluateFlowStructure(object(model,"inherited_flow"),kind,query,true);if(gate.getString("status")=="cost_uncovered")return gate;
  if(kind=="operator") {
   auto f=semanticResetOperatorFeatures(query);auto op=string(object(object(query,"local_context"),"producer"),"operation");double value=price(object(models,op=="mux"?"Mux":"Add"),f);
   if(op=="mux")return O{{"status","diagnostic_delay_only"},{"operator_delay_ps",value},{"qualified_for_public_D",false}};
   auto delay=gate.getNumber("operator_delay_ps");if(!delay)throw std::runtime_error("missing retained delay");return O{{"status","diagnostic_estimate"},{"comb_area_um2",value},{"operator_delay_ps",*delay},{"qualified_for_public_D",false}};
  }
  if(kind=="G") {
   auto geometry=semanticResetReductionFeatures(query);auto f=features(object(geometry,"intensive"));const auto& m=object(models,"G");return O{{"status","diagnostic_estimate"},{"comb_area_um2",price(object(m,"area"),f)},{"operator_delay_ps",price(object(m,"delay"),f)},{"qualified_for_public_D",false}};
  }
  throw std::runtime_error("unknown load-pressure family");
 }catch(const std::exception& e){return O{{"status","cost_uncovered"},{"reason",std::string(e.what())}};}
}
}
