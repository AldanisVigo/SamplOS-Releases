// SPDX-License-Identifier: AGPL-3.0-only
// Offline stem inference using externally supplied compatible ONNX models.
// Uses ONNX Runtime C API. No MPC Simple executable code is linked or executed.
#include <onnxruntime_c_api.h>
#include "dsp/real_fft.h"
#include <cstdio>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <chrono>
#include <sys/resource.h>
namespace fs=std::filesystem;
constexpr int RATE=44100,FFT=4096,HOP=1024,BINS=1024,CORE=128,CONTEXT=64,TILE=256;
using C=std::complex<float>;
const OrtApi* api;
void check(OrtStatus* s){if(s){std::string e=api->GetErrorMessage(s);api->ReleaseStatus(s);throw std::runtime_error(e);}}
uint16_t u16(const uint8_t* p){return p[0]|(uint16_t(p[1])<<8);}
uint32_t u32(const uint8_t* p){return u16(p)|(uint32_t(u16(p+2))<<16);}
void put16(std::ostream& o,uint16_t v){char b[2]={char(v),char(v>>8)};o.write(b,2);}
void put32(std::ostream& o,uint32_t v){put16(o,v);put16(o,v>>16);}
struct Audio{int rate;std::vector<std::array<float,2>> samples;};
Audio readwav(const fs::path& path){
 std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot open input WAV");
 std::vector<uint8_t>b((std::istreambuf_iterator<char>(f)),{});
 if(b.size()<12||memcmp(b.data(),"RIFF",4)||memcmp(b.data()+8,"WAVE",4))throw std::runtime_error("Expected a RIFF WAV file");
 int tag=0,ch=0,rate=0,bits=0,align=0;size_t start=0,len=0;
 for(size_t p=12;p+8<=b.size();){size_t n=u32(&b[p+4]);if(n>b.size()-p-8)throw std::runtime_error("Truncated WAV chunk");
  if(!memcmp(&b[p],"fmt ",4)){if(n<16)throw std::runtime_error("Invalid WAV format");auto q=&b[p+8];tag=u16(q);ch=u16(q+2);rate=u32(q+4);align=u16(q+12);bits=u16(q+14);if(tag==65534&&n>=40)tag=u16(q+24);}
  if(!memcmp(&b[p],"data",4)){start=p+8;len=n;}p+=8+n+(n&1);
 }
 if(!start||!len||ch<1||ch>2||rate<8000||rate>192000||align!=ch*(bits/8)||!((tag==1&&(bits==16||bits==24||bits==32))||(tag==3&&bits==32)))throw std::runtime_error("Unsupported WAV format (use mono/stereo PCM16/24/32 or float32)");
 Audio a{rate,{}};a.samples.resize(len/align);
 if(a.samples.size()>size_t(rate)*30)throw std::runtime_error("Prototype limit: 30 seconds per sample");
 for(size_t i=0;i<a.samples.size();++i)for(int c=0;c<2;++c){auto q=&b[start+i*align+std::min(c,ch-1)*(bits/8)];float v;
  if(tag==3)memcpy(&v,q,4);else if(bits==16)v=int16_t(u16(q))/32768.f;else if(bits==24){int32_t n=q[0]|(q[1]<<8)|(q[2]<<16);if(n&0x800000)n|=~0xffffff;v=n/8388608.f;}else v=int32_t(u32(q))/2147483648.f;
  if(!std::isfinite(v))throw std::runtime_error("Input has non-finite samples");
  a.samples[i][c]=v;
 }return a;
}
Audio resample(Audio a){
 if(a.rate==RATE)return a;
 Audio out{RATE,{}};out.samples.resize(size_t(std::llround(double(a.samples.size())*RATE/a.rate)));
 double cutoff=std::min(1.,double(RATE)/a.rate)*.95;
 for(size_t i=0;i<out.samples.size();++i){double pos=double(i)*a.rate/RATE;int64_t center=int64_t(pos);double sum[2]={0,0},norm=0;
  for(int k=-32;k<=32;++k){int64_t j=center+k;double d=pos-j;if(std::abs(d)>=32)continue;double z=d*cutoff;double w=(std::abs(z)<1e-12?1:sin(M_PI*z)/(M_PI*z))*cutoff*(.5+.5*cos(M_PI*d/32));
   if(j>=0&&size_t(j)<a.samples.size()){norm+=w;for(int c=0;c<2;++c)sum[c]+=a.samples[j][c]*w;}
  }for(int c=0;c<2;++c)out.samples[i][c]=norm?float(sum[c]/norm):0;
 }return out;
}
// Reuse the prepared FFT and its packed buffer for the whole job.
class RealSpectrum {
public:
    void forward() { fft.forward(time.data()); }
    void inverse() { fft.inverse(time.data()); }
    C bin(int index) const { return {time[2 * index], time[2 * index + 1]}; }
    void setBin(int index, C value) {
        time[2 * index] = value.real();
        time[2 * index + 1] = value.imag();
    }

    alignas(64) std::array<float, FFT + 2> time {};

private:
    static_assert(FFT == (1 << 12), "stem FFT order must match its window");
    dsp::RealFft fft {12};
};
void writewav(const fs::path& path,const std::vector<std::array<float,2>>& a){
 // Float WAV retains peaks without clipping; stock import compatibility is checked separately.
 std::ofstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Cannot create output WAV");uint32_t n=uint32_t(a.size()*8);
 f.write("RIFF",4);put32(f,36+n);f.write("WAVEfmt ",8);put32(f,16);put16(f,3);put16(f,2);put32(f,RATE);put32(f,RATE*8);put16(f,8);put16(f,32);f.write("data",4);put32(f,n);
 for(auto frame:a)for(float v:frame){uint32_t bits;memcpy(&bits,&v,4);put32(f,bits);}
 if(!f)throw std::runtime_error("Output write failed");
}
std::string statuspath;
void live(const char* phase,int percent,const std::string& message){
 if(statuspath.empty())return;
 std::string temp=statuspath+".worker-tmp";
 {std::ofstream f(temp);f<<phase<<" "<<percent<<"\n"<<message<<"\n";if(!f)return;}
 std::rename(temp.c_str(),statuspath.c_str());
}
int main(int argc,char**argv){try{
 if(argc>5)statuspath=argv[5];
 live("starting",0,"Reading WAV");
 // Lower scheduling priority directly; embedded firmware may not ship a nice utility.
 (void)setpriority(PRIO_PROCESS,0,10);
 if(argc<4){std::cerr<<"Usage: stem-worker MODEL_DIR INPUT.wav OUTPUT_DIR [THREADS [PROGRESS [STEM_MASK]]]\n";return 2;}
 int selected=argc>6?atoi(argv[6]):15;if(selected<1||selected>15)throw std::runtime_error("Select at least one stem");int total=0;for(int z=0;z<4;++z)if(selected&(1<<z))++total;int completed=0;
 int threads=argc>4?std::max(1,std::min(8,atoi(argv[4]))):2;auto begin=std::chrono::steady_clock::now();Audio audio=resample(readwav(argv[2]));size_t n=audio.samples.size();
 fs::path output=argv[3];if(fs::exists(output))throw std::runtime_error("Output directory already exists; choose a new directory");fs::create_directories(output);
 std::array<float,FFT>window;for(int i=0;i<FFT;++i)window[i]=float(.5-.5*cos(2*M_PI*i/FFT));
 size_t padded=n+2*FFT+HOP,frames=(padded-FFT)/HOP+1;
 std::vector<C>spec(frames*(FFT/2+1)*2);
 RealSpectrum transform;
 std::vector<float>mag(frames*BINS*2);
 std::array<std::vector<float>,4> power;
 for(int stem=0;stem<4;++stem)
  if(selected&(1<<stem))power[stem].resize(mag.size());
 for(size_t t=0;t<frames;++t)for(int c=0;c<2;++c){for(int i=0;i<FFT;++i){int64_t pos=int64_t(t*HOP+i)-FFT;transform.time[i]=pos>=0&&size_t(pos)<n?audio.samples[pos][c]*window[i]:0;}
  transform.forward();for(int k=0;k<=FFT/2;++k){const C value=transform.bin(k);spec[(t*(FFT/2+1)+k)*2+c]=value;if(k<BINS)mag[(t*BINS+k)*2+c]=std::abs(value);}}
 api=OrtGetApiBase()->GetApi(ORT_API_VERSION);OrtEnv*env=nullptr;OrtSessionOptions*opts=nullptr;OrtMemoryInfo*mem=nullptr;
 check(api->CreateEnv(ORT_LOGGING_LEVEL_WARNING,"forge-stems",&env));check(api->CreateSessionOptions(&opts));check(api->SetIntraOpNumThreads(opts,threads));check(api->SetInterOpNumThreads(opts,1));check(api->DisableCpuMemArena(opts));check(api->CreateCpuMemoryInfo(OrtArenaAllocator,OrtMemTypeDefault,&mem));
 const char*stems[]={"vocals","drums","bass","other"};const char*inputnames[]={"magnitude"};const char*outputnames[]={"mask"};std::vector<float>tile(2*TILE*BINS);int64_t shape[]={1,2,TILE,BINS};
 for(int s=0;s<4;++s){if(!(selected&(1<<s)))continue;live("running",completed*92/total,"Loading "+std::string(stems[s]));OrtSession*session=nullptr;check(api->CreateSession(env,(fs::path(argv[1])/(std::string(stems[s])+".onnx")).c_str(),opts,&session));
  for(size_t start=0;start<frames;start+=CORE){std::fill(tile.begin(),tile.end(),0);for(int c=0;c<2;++c)for(int t=0;t<TILE;++t){int64_t src=int64_t(start)+t-CONTEXT;if(src>=0&&size_t(src)<frames)for(int k=0;k<BINS;++k)tile[(c*TILE+t)*BINS+k]=mag[(src*BINS+k)*2+c];}
   OrtValue*input=nullptr,*result=nullptr;check(api->CreateTensorWithDataAsOrtValue(mem,tile.data(),tile.size()*4,shape,4,ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,&input));check(api->Run(session,nullptr,inputnames,&input,1,outputnames,1,&result));float*mask=nullptr;check(api->GetTensorMutableData(result,(void**)&mask));
   for(size_t t=0;t<std::min(size_t(CORE),frames-start);++t)for(int k=0;k<BINS;++k)for(int c=0;c<2;++c){float v=std::clamp(mask[(c*TILE+t+CONTEXT)*BINS+k],0.f,1.f)*mag[((start+t)*BINS+k)*2+c];power[s][((start+t)*BINS+k)*2+c]=v*v;}
   live("running",int(92*(completed+double(std::min(start+CORE,frames))/frames)/total),"Separating "+std::string(stems[s]));api->ReleaseValue(result);api->ReleaseValue(input);std::cout<<"progress "<<stems[s]<<" "<<std::min(start+CORE,frames)<<"/"<<frames<<std::endl;
  }api->ReleaseSession(session);++completed;
 }
 completed=0;
 for(int s=0;s<4;++s){if(!(selected&(1<<s)))continue;live("writing",92+completed*8/total,"Writing "+std::string(stems[s])+".wav");std::vector<std::array<float,2>>y(padded);std::vector<float>norm(padded);
  for(size_t t=0;t<frames;++t){for(int c=0;c<2;++c){for(int k=0;k<=FFT/2;++k){float ratio=s==3?1:0;if(k<BINS){const size_t bin=(t*BINS+k)*2+c;
     if(selected==15){float den=1e-10f;for(const auto& stem:power)den+=stem[bin];ratio=(power[s][bin]+2.5e-11f)/den;}
     else {float magnitude=mag[(t*BINS+k)*2+c];ratio=magnitude>1e-10f?std::sqrt(power[s][bin])/magnitude:0;}}transform.setBin(k,spec[(t*(FFT/2+1)+k)*2+c]*ratio);}
    transform.inverse();for(int i=0;i<FFT;++i)y[t*HOP+i][c]+=transform.time[i]*(window[i]/FFT);}
   for(int i=0;i<FFT;++i)norm[t*HOP+i]+=window[i]*window[i];}
  std::vector<std::array<float,2>>trim(n);for(size_t i=0;i<n;++i)for(int c=0;c<2;++c){float v=y[i+FFT][c]/std::max(norm[i+FFT],1e-10f);if(!std::isfinite(v))throw std::runtime_error("Non-finite stem output");trim[i][c]=v;}writewav(output/(std::string(stems[s])+".wav"),trim);++completed;
 }
 api->ReleaseMemoryInfo(mem);api->ReleaseSessionOptions(opts);api->ReleaseEnv(env);
 std::ofstream(output/"COMPLETE")<<total<<" stems; mask="<<selected<<"; 44100 Hz stereo float WAV; frames="<<n<<"\n";
 live("done",100,std::to_string(total)+(total==1?" stem saved":" stems saved"));
 std::cout<<"done seconds="<<std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count()<<std::endl;return 0;
}catch(const std::exception&e){live("error",0,e.what());std::cerr<<"stem-worker: "<<e.what()<<std::endl;return 1;}}
