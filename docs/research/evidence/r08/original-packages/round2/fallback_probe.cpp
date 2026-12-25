// Research-only. Conditional interval certificate relative to the same binary64 term semantics.
#include "lut_probe.cpp"
struct Cert { Hash digest{}; int reason=0, cell=-1; }; // 1 branch, 2 final integer; 3 range
// q is residue mod 1024, E is error radius in fixed-point ticks.
// For q +/- E crossing modulo boundary, refuse rather than infer a branch.
bool classify(W q,W E,W mask,W limit,bool& c){
 if(E>q||E>mask-q)return false;
 if(q+E<=limit){c=true;return true;}
 if(q-E>limit){c=false;return true;}
 return false;
}
template<int F> using LTable=std::array<W,4096*16>;
template<int F> LTable<F> table(const Job& j){LTable<F> t{};for(int i=0;i<4096;++i)for(int v=0;v<16;++v)t[i*16+v]=quant(j.coef[i]*double(v),F,true);return t;}
template<int F> Cert certified(const Job& j,const Input& in,const LTable<F>& t){
 constexpr W mask=(W(1024)<<F)-1, scale=W(1)<<F;
 const W limit=W(std::ldexp(0.02,F+10));
 W sw=0,se=0,prev=0;Hash mixed{};bool c=true;
 for(int r=0;r<64;++r){W q=0,E=0;for(int k=0;k<64;++k){int i=r*64+k;
  if(!classify(sw,se,mask,limit,c))return {{},1,i};
  B v=in.v[k]; W inc=0;
  if(v){if(c){double x=nonlinear(j.m[i]*double(in.x)*double(v)+double(in.nonce&255),nullptr)*double(v)*1234.0;if(!(x>=0&&x<80000))return {{},3,i};inc=quant(x,F,true);}else inc=t[i*16+v];
   // A positive or zero term may be rounded in the quantizer; 1 tick bounds <=0.5 tick + 2^-31*2^F for F<=28.
   ++E;
  }
  q=(q+inc)&mask;sw=q;se=E;
 }
 // Integer floor must be unambiguous (even at a modular wrap). Check local fractional part.
 W fracbits=q&(scale-1);if(E>fracbits||E>=scale-fracbits)return {{},2,r*64+63};
 W integer=q>>F;if(r%2==0)prev=integer;else mixed[r/2]=B((prev+integer)&255)^in.h[r/2];}
 auto d=blake(mixed.data(),32);std::reverse(d.begin(),d.end());return {d,0,-1};}
struct Metric{W n=0,raw_mismatch=0,branch_mismatch=0,cert=0,unc_branch=0,unc_row=0,unc_range=0,miss=0,caught=0,unnecessary=0;};
void add(Metric& m,const Result& ref,const Result& raw,const Cert& cert){++m.n;bool wrong=ref.digest!=raw.digest;m.raw_mismatch+=wrong;m.branch_mismatch+=ref.branch!=raw.branch;if(cert.reason){m.unc_branch+=cert.reason==1;m.unc_row+=cert.reason==2;m.unc_range+=cert.reason==3;m.caught+=wrong;m.unnecessary+=!wrong;}else{++m.cert;m.miss+=cert.digest!=ref.digest||cert.digest!=raw.digest;}}
void emit(const char* name,const Metric& m){std::cout<<name<<','<<m.n<<','<<m.raw_mismatch<<','<<m.branch_mismatch<<','<<m.cert<<','<<m.unc_branch<<','<<m.unc_row<<','<<m.unc_range<<','<<m.caught<<','<<m.unnecessary<<','<<m.miss<<'\n';}
void check_fixture(){auto j=from_header(parse_header("4bcb9014fc4f038804e4864646e0a5f3ade8c45a2d6d045c17f677b8bdeb7ec9c37a125dec1ff5b3aede636385249aa091515a878c680e453ecd2795bf3778dff45247fd2669a9c3caca638900000000"));Input in(j,367);auto ref=run(j,in,{"ref",Mode::Ref});auto a=run(j,in,{"q22",Mode::Mod32,22,true});auto c=certified<22>(j,in,table<22>(j));std::cout<<"fixture_ref="<<hex(ref.digest)<<"\nfixture_q22="<<hex(a.digest)<<"\nfixture_reason="<<c.reason<<"\nfixture_cell="<<c.cell<<'\n';for(int r=0;r<64;++r){double x=ref.row[r];double y=a.row[r];if((W(x)&255)!=(W(y)&255))std::cout<<std::setprecision(17)<<"row="<<r<<",ref="<<x<<",q22_residue="<<y<<",ref_residue="<<std::fmod(x,1024.0)<<'\n';}if(ref.digest==a.digest||!c.reason)throw std::runtime_error("fixture not caught");}
#ifndef R08_NO_MAIN
int main(int argc,char**argv){try{selftest();if(argc>1&&std::string(argv[1])=="--fixture"){check_fixture();return 0;}W seed=argc>1?std::stoull(argv[1]):20261213;int per=argc>2?std::stoi(argv[2]):2500,jobs=argc>3?std::stoi(argv[3]):4;if(per<256||per>1000000||jobs<1||jobs>1000)throw std::runtime_error("range");Metric m22,m28;W tiered22=0,tiered28=0,tiered64=0,tieredmiss=0;std::ofstream corpus("corpus.csv"),fail("mismatches.csv"),perjob("per_job.csv");corpus<<"job,seed,header_nonce_zero,nonce_count\n";fail<<"job,nonce,header,ref,q22,q28,cert22_reason,cert22_cell,cert28_reason,cert28_cell\n";perjob<<"job,n,q22_mismatch,q28_mismatch,q22_fallback,q28_fallback\n";
for(int z=0;z<jobs;++z){W js=splitmix(seed);Job j(js);auto t22=table<22>(j);auto t28=table<28>(j);corpus<<z<<','<<js<<','<<hex(j.h)<<','<<per<<'\n';Metric l22,l28;for(int k=0;k<per;++k){U n=k==per-2?UINT32_MAX-1:k==per-1?UINT32_MAX:U(k);Input in(j,n);auto ref=run(j,in,{"ref",Mode::Ref});auto a=run(j,in,{"q22",Mode::Mod32,22,true});auto b=run(j,in,{"q28",Mode::Q64,28,true});auto c=certified<22>(j,in,t22);auto d=certified<28>(j,in,t28);add(m22,ref,a,c);add(m28,ref,b,d);add(l22,ref,a,c);add(l28,ref,b,d);Hash result;if(!c.reason){++tiered22;result=c.digest;}else if(!d.reason){++tiered28;result=d.digest;}else{++tiered64;result=run(j,in,{"ref",Mode::Ref}).digest;}tieredmiss+=result!=ref.digest;if(a.digest!=ref.digest||b.digest!=ref.digest||(!c.reason&&c.digest!=ref.digest)||(!d.reason&&d.digest!=ref.digest))fail<<z<<','<<n<<','<<hex(j.h)<<','<<hex(ref.digest)<<','<<hex(a.digest)<<','<<hex(b.digest)<<','<<c.reason<<','<<c.cell<<','<<d.reason<<','<<d.cell<<'\n';}perjob<<z<<','<<per<<','<<l22.raw_mismatch<<','<<l28.raw_mismatch<<','<<per-l22.cert<<','<<per-l28.cert<<'\n';std::cerr<<"job "<<z<<" complete\n";}
std::cout<<"config,n,raw_mismatch,nonce_branch_mismatch,certified,uncertain_branch,uncertain_row,uncertain_range,caught_raw_mismatch,unnecessary_fallback,certificate_failure\n";emit("q22",m22);emit("q28",m28);std::cout<<"tiered_q22="<<tiered22<<"\ntiered_q28="<<tiered28<<"\ntiered_fp64="<<tiered64<<"\ntiered_mismatch="<<tieredmiss<<'\n';return m22.miss||m28.miss||tieredmiss?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

#endif
