// Independent research-only implementation based on public algorithm semantics.
// HooHash V110 lineage: (c) 2024 Hoosat Oy and PePe-core developers.
// NOT the pinned Core/OpenLibm oracle. Default math library is system libm.
// No network, mining, or submission. Test only.
#include <array>
#include <algorithm>
#include <bit>
#include <cassert>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include <chrono>
using U=uint32_t; using W=uint64_t; using B=uint8_t;
using Hash=std::array<B,32>; using Header=std::array<B,80>;
constexpr std::array<U,8> IV={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
// Standalone scalar BLAKE3 for one chunk, unkeyed, 32-byte output only.
std::array<U,8> compress(std::array<U,8> cv, const B* bytes, size_t n, U flags){
  std::array<U,16> m{},s{}; for(size_t j=0;j<n;++j)m[j/4]|=U(bytes[j])<<(8*(j%4));
  std::copy(cv.begin(),cv.end(),s.begin()); std::copy_n(IV.begin(),4,s.begin()+8); s[14]=U(n);s[15]=flags;
  constexpr int perm[]={2,6,3,10,7,0,4,13,1,11,12,5,9,14,15,8};
  auto g=[&](int a,int b,int c,int d,U x,U y){s[a]+=s[b]+x;s[d]=std::rotr(s[d]^s[a],16);s[c]+=s[d];s[b]=std::rotr(s[b]^s[c],12);s[a]+=s[b]+y;s[d]=std::rotr(s[d]^s[a],8);s[c]+=s[d];s[b]=std::rotr(s[b]^s[c],7);};
  for(int r=0;r<7;++r){for(int i=0;i<4;++i)g(i,4+i,8+i,12+i,m[2*i],m[2*i+1]);for(int i=0;i<4;++i)g(i,4+(i+1)%4,8+(i+2)%4,12+(i+3)%4,m[8+2*i],m[9+2*i]);std::array<U,16> t;for(int i=0;i<16;++i)t[i]=m[perm[i]];m=t;}
  for(int i=0;i<8;++i){cv[i]=s[i]^s[i+8];}return cv;
}
Hash blake(const B* bytes,size_t n){if(n>128)throw std::runtime_error("length");auto c=IV;if(n>64){c=compress(c,bytes,64,1);c=compress(c,bytes+64,n-64,2|8);}else c=compress(c,bytes,n,1|2|8);Hash h{};for(int i=0;i<32;++i)h[i]=B(c[i/4]>>(8*(i%4)));return h;}
template<class A> std::string hex(const A& a){const char* t="0123456789abcdef";std::string x;for(B b:a){x+=t[b>>4];x+=t[b&15];}return x;}
W getle(const B* p){W v=0;for(int i=0;i<8;++i)v|=W(p[i])<<(8*i);return v;}
W splitmix(W& x){W z=(x+=0x9e3779b97f4a7c15ULL);z=(z^(z>>30))*0xbf58476d1ce4e5b9ULL;z=(z^(z>>27))*0x94d049bb133111ebULL;return z^(z>>31);}
struct Job {Header h{}; std::array<double,4096> m{},coef{}; explicit Job(W seed){for(int i=0;i<76;++i)h[i]=B(splitmix(seed)>>56);auto d=blake(h.data(),80);W a=getle(d.data()),b=getle(d.data()+8),c=getle(d.data()+16),e=getle(d.data()+24);for(int i=0;i<4096;++i){W r=std::rotl(a+e,23)+a,t=b<<17;c^=a;e^=b;b^=c;a^=e;c^=t;e=std::rotl(e,45);m[i]=(double(U(r))/double(UINT32_MAX))*1e6;coef[i]=m[i]*0.0001;}}};
struct Input{Hash h;U x=0;U nonce;std::array<B,64> v;Input(const Job& j,U n):nonce(n){auto a=j.h;for(int k=0;k<4;++k)a[76+k]=B(n>>(8*k));h=blake(a.data(),80);for(int k=0;k<32;++k){x^=U(h[k])<<(8*(3-k%4));v[2*k]=h[k]>>4;v[2*k+1]=h[k]&15;}}};
constexpr double PI=3.14159265358979323846;
double frac(double z){return z-std::floor(z);} 
double residue(double p){return frac(p/1024.0);}
struct Counts{W complex=0,zero_complex=0,zero_simple=0,family[3]{},adjust[4]{},nonfinite=0; double max_input=0,max_term=0,max_row=0,min_branch=1,min_row=1;W near_branch[4]{},near_row[4]{};};
constexpr double levels[]={1e-3,1e-5,1e-7,1e-9};
double nonlinear(double x,Counts* c){double f=frac((x*1e-6)/8.0),g=frac((x*1e-6)/4.0);int family=f<0.33?0:f<0.66?1:2;int op=g<0.25?0:g<0.5?1:g<0.75?2:3;double a=1+g;double z=op==0?x+a:op==1?x-a:op==2?x*a:x/a;if(c){++c->family[family];++c->adjust[op];c->max_input=std::max(c->max_input,x);}double t;if(family==0)t=std::exp(std::sin(z)+std::cos(z));else if(family==1){if(std::abs(z-PI/2)<1e-9||std::abs(z-3*PI/2)<1e-9)t=0;else{double y=std::sin(z);t=y*y;}}else t=1/std::sqrt(std::abs(z)+1);if(!std::isfinite(t)){if(c)++c->nonfinite;throw std::runtime_error("nonfinite: exceptional Core loop not modeled; abort");}return t;}
struct Result {Hash mixed{},digest{};std::array<B,4096> branch{};std::array<double,4096> term{};std::array<double,64> row{};};
enum class Mode{Ref,Cache,Skip,Q64,Mod32,FP32};struct Config{std::string name;Mode mode;int f=0;bool rne=true;};
// Safe range here: terms <= 1e5, scale <= 2^32. Sum checked before use.
W quant(double t,int f,bool rne){double d=std::ldexp(t,f);if(!(d>=0&&d<0x1p63))throw std::runtime_error("quant range");return W(rne?std::nearbyint(d):std::floor(d));}
Result run(const Job& j,const Input& in,Config cfg,Counts* count=nullptr){Result out;double sw=0;W prev=0;for(int r=0;r<64;++r){double p=0;W q=0;for(int k=0;k<64;++k){int i=r*64+k;B v=in.v[k];bool c=sw<=0.02;out.branch[i]=c;double t=0;if(c){if(count){++count->complex;if(v==0)++count->zero_complex;}if(v||cfg.mode==Mode::Ref||cfg.mode==Mode::Cache)t=nonlinear(j.m[i]*double(in.x)*double(v)+double(in.nonce&255),count)*double(v)*1234.0;}else{if(count&&v==0)++count->zero_simple;t=(cfg.mode==Mode::Ref?j.m[i]*0.0001:j.coef[i])*double(v);}out.term[i]=t;
 if(cfg.mode==Mode::Q64||cfg.mode==Mode::Mod32){W inc=quant(t,cfg.f,cfg.rne);if(cfg.mode==Mode::Mod32){q=U(U(q)+U(inc));}else{if(UINT64_MAX-q<inc)throw std::runtime_error("sum overflow");q+=inc;}W mask=(W(1024)<<cfg.f)-1;sw=std::ldexp(double(q&mask),-cfg.f-10);p=std::ldexp(double(q),-cfg.f);}else if(cfg.mode==Mode::FP32){p=double(float(float(p)+float(t)));sw=residue(p);}else{p+=t;sw=residue(p);}if(count){count->max_term=std::max(count->max_term,t);double margin=std::min({sw,1-sw,std::abs(sw-0.02)})*1024;count->min_branch=std::min(count->min_branch,margin);for(int a=0;a<4;++a)count->near_branch[a]+=margin<levels[a];}}
 out.row[r]=p;W integer=(cfg.mode==Mode::Q64||cfg.mode==Mode::Mod32)?q>>cfg.f:W(p);if(count){count->max_row=std::max(count->max_row,p);double d=std::abs(p-std::nearbyint(p));count->min_row=std::min(count->min_row,d);for(int a=0;a<4;++a)count->near_row[a]+=d<levels[a];}if(r%2==0)prev=integer;else out.mixed[r/2]=B((prev+integer)&255)^in.h[r/2];}out.digest=blake(out.mixed.data(),32);std::reverse(out.digest.begin(),out.digest.end());return out;}
struct Stats{W n=0,equal=0,bytes_equal=0,branch_diff=0,nonce_branch_diff=0,row_byte_diff=0,first_diff[4096]{},tp[3]{},fn[3]{},fp[3]{},positives[3]{};double max_term_delta_same_branch=0;};
bool target(const Hash& h,int bits){ // Core output reversed; little-endian uint256. High bytes are at end.
 for(int i=0;i<bits;++i){if(h[31-i/8]&(1u<<(7-i%8)))return false;}return true;}
void compare(Stats& s,const Result& ref,const Result& x){++s.n;s.equal+=ref.digest==x.digest;s.bytes_equal+=ref.mixed==x.mixed;int first=-1;for(int i=0;i<4096;++i){if(ref.branch[i]!=x.branch[i]){++s.branch_diff;if(first<0)first=i;}else s.max_term_delta_same_branch=std::max(s.max_term_delta_same_branch,std::abs(ref.term[i]-x.term[i]));}if(first>=0){++s.nonce_branch_diff;++s.first_diff[first];}for(int i=0;i<32;++i)s.row_byte_diff+=ref.mixed[i]!=x.mixed[i];int bits[]={4,8,12};for(int i=0;i<3;++i){bool r=target(ref.digest,bits[i]),a=target(x.digest,bits[i]);s.positives[i]+=r;s.tp[i]+=r&&a;s.fn[i]+=r&&!a;s.fp[i]+=!r&&a;}}
void selftest(){const B empty[1]={0};if(hex(blake(empty,0))!="af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262")throw std::runtime_error("BLAKE3 empty");const B abc[]={'a','b','c'};if(hex(blake(abc,3))!="6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85")throw std::runtime_error("BLAKE3 abc");if(std::fegetround()!=FE_TONEAREST)throw std::runtime_error("rounding mode");if(quant(0.5,0,true)!=0||quant(1.5,0,true)!=2||quant(1.9,0,false)!=1)throw std::runtime_error("rounding");if(U(UINT32_MAX+U(1))!=0)throw std::runtime_error("modulo");if(!(residue(20.48)<=0.02)||residue(std::nextafter(20.48,INFINITY))<=0.02)throw std::runtime_error("predicate");}
int main(int argc,char**argv){try{selftest();int per=argc>1?std::stoi(argv[1]):2500;int jobs=argc>2?std::stoi(argv[2]):4;W seed=argc>3?std::stoull(argv[3]):20261210;if(per<256||per>1000000||jobs<1||jobs>1000)throw std::runtime_error("invalid range");std::vector<Config> cfg={{"cache-exact",Mode::Cache},{"skip-zero",Mode::Skip},{"fp32-acc",Mode::FP32}};for(int f:{12,16,20,22,24,26,28,30,32})for(bool r:{true,false})cfg.push_back({"q64-"+std::to_string(f)+(r?"-rne":"-trunc"),Mode::Q64,f,r});for(int f:{12,16,20,22})for(bool r:{true,false})cfg.push_back({"mod32-"+std::to_string(f)+(r?"-rne":"-trunc"),Mode::Mod32,f,r}); // modulus is 2^32; f<22 must explicitly mask for modulo 1024 (not required for low 10 bits).
 std::vector<Stats> total(cfg.size());Counts counts;auto start=std::chrono::steady_clock::now();std::ofstream manifest("corpus.csv"),digests("reference_digests.csv"),perjob("per_job.csv"),diff("first_branch_divergence.csv");manifest<<"job,seed,header_nonce_zero,nonce_count\n";digests<<"job,nonce,digest\n";perjob<<"job,config,n,digest_equal,nonce_branch_diff\n";diff<<"config,cell,count\n";
 for(int z=0;z<jobs;++z){W js=splitmix(seed);Job j(js);manifest<<z<<','<<js<<','<<hex(j.h)<<','<<per<<'\n';std::vector<Stats> local(cfg.size());for(int k=0;k<per;++k){U n=k==per-2?UINT32_MAX-1:k==per-1?UINT32_MAX:U(k);Input in(j,n);auto ref=run(j,in,{"reference",Mode::Ref},&counts);digests<<z<<','<<n<<','<<hex(ref.digest)<<'\n';for(size_t a=0;a<cfg.size();++a){auto cand=run(j,in,cfg[a]);compare(local[a],ref,cand);}}
 for(size_t a=0;a<cfg.size();++a){auto& t=total[a];auto& l=local[a];perjob<<z<<','<<cfg[a].name<<','<<l.n<<','<<l.equal<<','<<l.nonce_branch_diff<<'\n';t.n+=l.n;t.equal+=l.equal;t.bytes_equal+=l.bytes_equal;t.branch_diff+=l.branch_diff;t.nonce_branch_diff+=l.nonce_branch_diff;t.row_byte_diff+=l.row_byte_diff;t.max_term_delta_same_branch=std::max(t.max_term_delta_same_branch,l.max_term_delta_same_branch);for(int i=0;i<4096;++i)t.first_diff[i]+=l.first_diff[i];for(int i=0;i<3;++i){t.tp[i]+=l.tp[i];t.fn[i]+=l.fn[i];t.fp[i]+=l.fp[i];t.positives[i]+=l.positives[i];}}std::cerr<<"job "<<z<<" completed\n";}
 std::cout<<"config,n,digest_equal,mixed_equal,branch_cell_diff,nonce_branch_diff,mixed_byte_diff,tp4,fn4,fp4,pos4,tp8,fn8,fp8,pos8,tp12,fn12,fp12,pos12\n";for(size_t a=0;a<cfg.size();++a){auto& t=total[a];std::cout<<cfg[a].name<<','<<t.n<<','<<t.equal<<','<<t.bytes_equal<<','<<t.branch_diff<<','<<t.nonce_branch_diff<<','<<t.row_byte_diff;for(int i=0;i<3;++i)std::cout<<','<<t.tp[i]<<','<<t.fn[i]<<','<<t.fp[i]<<','<<t.positives[i];std::cout<<'\n';for(int i=0;i<4096;++i)if(t.first_diff[i])diff<<cfg[a].name<<','<<i<<','<<t.first_diff[i]<<'\n';}
 std::ofstream c("branch_summary.txt");c<<std::setprecision(17)<<"nonces="<<W(per)*jobs<<"\ncells="<<W(per)*jobs*4096<<"\ncomplex="<<counts.complex<<"\nzero_complex="<<counts.zero_complex<<"\nzero_simple="<<counts.zero_simple<<"\nmedium="<<counts.family[0]<<"\nintermediate="<<counts.family[1]<<"\nhigh="<<counts.family[2]<<"\nnonfinite="<<counts.nonfinite<<"\nmax_input="<<counts.max_input<<"\nmax_term="<<counts.max_term<<"\nmax_row="<<counts.max_row<<"\nmin_branch_margin="<<counts.min_branch<<"\nmin_row_margin="<<counts.min_row<<'\n';for(int i=0;i<4;++i)c<<"adjust_"<<i<<'='<<counts.adjust[i]<<"\nnear_branch_"<<levels[i]<<'='<<counts.near_branch[i]<<"\nnear_row_"<<levels[i]<<'='<<counts.near_row[i]<<'\n';c<<"wall_seconds="<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
