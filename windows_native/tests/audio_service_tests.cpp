#include "atl/audio_service.h"
#include <iostream>
#include <stdexcept>
namespace { void require(bool v,const char* m){if(!v)throw std::runtime_error(m);} }
int main(){try{
 atl::android::AudioOutputQueue q(4096);
 const std::int16_t a[]={1,-1,2,-2};
 q.submit(48000,2,a,4); require(q.queued_bytes()==sizeof(a),"queue byte accounting");
 atl::android::PcmBlock block; require(q.try_pop(block),"queued PCM block available");
 require(block.sample_rate==48000&&block.channels==2&&block.samples.size()==4,"PCM block format preserved");
 require(q.queued_bytes()==0,"queue drains");
 bool mismatch=false;try{q.submit(48000,2,a,3);}catch(const atl::android::AudioError&){mismatch=true;}
 require(mismatch,"partial stereo frame rejected");
 bool too_large=false;try{std::int16_t big[3000]{};q.submit(44100,2,big,3000);}catch(const atl::android::AudioError&){too_large=true;}
 require(too_large,"audio queue capacity enforced");
 q.submit(44100,1,a,2);q.clear();require(q.queued_bytes()==0,"queue clear");
 std::cout<<"Audio output queue tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
