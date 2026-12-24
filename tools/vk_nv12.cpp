// SPDX-License-Identifier: GPL-2.0-only
#include <vulkan/vulkan.hpp>
#include <chrono>
#include <sys/mman.h>
#include <unistd.h>
#include <cstdio>
#include <fstream>
#include <random>
#include <stdexcept>
#include <vector>

using namespace std;
using Clock = chrono::steady_clock;
constexpr size_t W=1920, H=1080, N=W*H, RAW=N*4+4, NV=N*3/2;
using Bytes = vector<uint8_t>;

static Bytes reference(const Bytes &src) {
    Bytes out(NV);
    for (size_t i=0; i<N; i++) {
        auto p = &src[4*i];
        out[i] = 16 + (25*p[0]+129*p[1]+66*p[2]+128)/256;
        if ((i%W)%2 || (i/W)%2) continue;
        int u=0, v=0;
        for (size_t j : {i,i+1,i+W,i+W+1}) {
            int b=src[4*j], g=src[4*j+1], r=src[4*j+2];
            u += 112*b-74*g-38*r;
            v += 112*r-94*g-18*b;
        }
        size_t k = N + i/W/2*W + i%W;
        out[k] = (u+131584)/1024;
        out[k+1] = (v+131584)/1024;
    }
    return out;
}

static int run(vk::PhysicalDevice gpu, uint32_t family, const Bytes &input,
               const Bytes &expected, const string &mode) {
    float priority=1;
    vk::DeviceQueueCreateInfo queueInfo({},family,1,&priority);
    auto dev=gpu.createDeviceUnique({{},1,&queueInfo});
    auto queue=dev->getQueue(family,0);
    vk::UniqueDeviceMemory mem;
    auto buf=dev->createBufferUnique({{},RAW+NV,vk::BufferUsageFlagBits::eStorageBuffer});
    auto req=dev->getBufferMemoryRequirements(*buf);
    auto props=gpu.getMemoryProperties();
    auto needed=vk::MemoryPropertyFlagBits::eHostVisible|vk::MemoryPropertyFlagBits::eHostCoherent;
    uint32_t type=UINT32_MAX;
    for (uint32_t i=0; i<props.memoryTypeCount; ++i) {
        auto flags=props.memoryTypes[i].propertyFlags;
        if (!(req.memoryTypeBits & (1u<<i)) || (flags&needed)!=needed) continue;
        type=i;
        if (flags&vk::MemoryPropertyFlagBits::eHostCached) break;
    }
    if (type==UINT32_MAX) throw runtime_error("No coherent host buffer");
    mem=dev->allocateMemoryUnique({req.size,type});
    dev->bindBufferMemory(*buf,*mem,0);
    auto mapped=static_cast<uint8_t*>(dev->mapMemory(*mem,0,req.size));

    constexpr auto storage=vk::DescriptorType::eStorageBuffer;
    constexpr auto compute=vk::ShaderStageFlagBits::eCompute;
    vk::DescriptorSetLayoutBinding binding(0,storage,1,compute);
    auto layout=dev->createDescriptorSetLayoutUnique({{},1,&binding});
    auto pipeLayout=dev->createPipelineLayoutUnique({{},1,&*layout});
    vk::DescriptorPoolSize poolSize(storage,1);
    auto pool=dev->createDescriptorPoolUnique({{},1,1,&poolSize});
    auto set=dev->allocateDescriptorSets({*pool,1,&*layout}).front();
    vk::DescriptorBufferInfo info(*buf,0,RAW+NV);
    vk::WriteDescriptorSet write(set,0,0,1,storage,nullptr,&info);
    dev->updateDescriptorSets(write,{});

    ifstream file(SHADER_PATH,ios::binary|ios::ate);
    auto size=file.tellg();
    if (size<=0 || size%4) throw runtime_error("Bad SPIR-V");
    vector<uint32_t> code(size/4);
    if (!file.seekg(0).read(reinterpret_cast<char*>(code.data()),size))
        throw runtime_error("Short SPIR-V");
    auto shader=dev->createShaderModuleUnique({{},code.size()*4,code.data()});
    auto pipe=dev->createComputePipelineUnique({},{{},{{},compute,*shader,"main"},*pipeLayout}).value;
    auto commands=dev->createCommandPoolUnique({{},family});
    auto cmd=dev->allocateCommandBuffers({*commands,vk::CommandBufferLevel::ePrimary,1}).front();
    cmd.begin(vk::CommandBufferBeginInfo{});
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute,*pipe);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute,*pipeLayout,0,set,{});
    cmd.dispatch(60,68,1);
    vk::MemoryBarrier barrier(vk::AccessFlagBits::eShaderWrite,vk::AccessFlagBits::eHostRead);
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,vk::PipelineStageFlagBits::eHost,{},barrier,{},{});
    cmd.end();
    auto fence=dev->createFenceUnique({});
    auto dispatch=[&] {
        dev->resetFences(*fence);
        queue.submit(vk::SubmitInfo(0,nullptr,nullptr,1,&cmd),*fence);
        if (dev->waitForFences(*fence,true,UINT64_MAX)!=vk::Result::eSuccess)
            throw runtime_error("Compute failed");
    };
    memcpy(mapped,input.data(),RAW);
    dispatch();
    if (memcmp(mapped+RAW,expected.data(),NV)) throw runtime_error("NV12 mismatch");
    fprintf(stderr,"%s | NV12 verified (%zu bytes)\n",gpu.getProperties().deviceName.data(),NV);
    // XBGR and XRGB must encode the same colors, regardless of alpha.
    memcpy(mapped,input.data(),RAW);
    for (size_t i=0; i<N; ++i) {
        swap(mapped[4*i],mapped[4*i+2]);
        mapped[4*i+3]^=255;
    }
    mapped[4*N]=1;
    dispatch();
    if (memcmp(mapped+RAW,expected.data(),NV)) throw runtime_error("XBGR mismatch");
    if (mode=="--filter" || mode=="--service") {
        auto shared=static_cast<uint8_t*>(mmap(nullptr,RAW,PROT_READ|PROT_WRITE,MAP_SHARED,0,0));
        if (shared==MAP_FAILED) return 1;
        if (mode=="--service") {
            if (::write(1,"R",1)!=1) return 1;
        } else {
            fprintf(stderr,"READY\n");
        }
        uint64_t count=0;
        double ms=0;
        for (;;) {
            char token;
            ssize_t n=read(1,&token,1);
            if (n==0) break;
            if (n!=1 || token!='F' || shared[4*N]>1) return 1;
            auto start=Clock::now();
            memcpy(mapped,shared,RAW-3);
            try { dispatch(); } catch (...) { return 1; }
            memcpy(shared,mapped+RAW,NV);
            ms+=chrono::duration<double,milli>(Clock::now()-start).count();
            ++count;
            if (::write(1,"V",1)!=1) return 1;
        }
        munmap(shared,RAW);
        if (count) fprintf(stderr,"Vulkan + copies: %.2f ms/frame (%llu frames)\n",ms/count,static_cast<unsigned long long>(count));
        return count ? 0 : 1;
    }
    Bytes result(NV);
    double times[3]={};
    constexpr int count=60;
    for (int i=0; i<count; ++i) {
        auto a=Clock::now();
        memcpy(mapped,input.data(),RAW);
        auto b=Clock::now();
        dispatch();
        auto c=Clock::now();
        memcpy(result.data(),mapped+RAW,NV);
        auto d=Clock::now();
        times[0]+=chrono::duration<double,milli>(b-a).count()/count;
        times[1]+=chrono::duration<double,milli>(c-b).count()/count;
        times[2]+=chrono::duration<double,milli>(d-c).count()/count;
        if (result!=expected) throw runtime_error("Unstable NV12");
    }
    fprintf(stderr,"60 frames | input %.2f ms | dispatch + wait %.2f ms | output %.2f ms | total %.2f ms\n",
            times[0],times[1],times[2],times[0]+times[1]+times[2]);
    return 0;
}

int main(int argc,char **argv) try {
    if (argc!=2) return 2;
    string mode=argv[1];
    if (mode!="--bench" && mode!="--filter" && mode!="--service" && mode!="--self-test") return 2;
    Bytes input(RAW);
    mt19937 random(42);
    for (auto &b : input) b=random()&255;
    fill_n(input.begin()+4*N,4,0);
    for (size_t row : {size_t(0), W}) {
        fill_n(input.begin()+4*row,8,0);
        fill_n(input.begin()+4*row+8,8,255);
    }
    auto expected=reference(input);
    if (expected[0]!=16 || expected[2]!=235 || expected[N]!=128 || expected[N+3]!=128) return 1;
    if (mode=="--self-test") return 0;
    auto instance=vk::createInstanceUnique(vk::InstanceCreateInfo{});
    for (auto gpu : instance->enumeratePhysicalDevices()) {
        auto type=gpu.getProperties().deviceType;
        if (type==vk::PhysicalDeviceType::eCpu) continue;
        auto families=gpu.getQueueFamilyProperties();
        for (uint32_t i=0; i<families.size(); ++i) {
            if (!(families[i].queueFlags&vk::QueueFlagBits::eCompute)) continue;
            try { return run(gpu,i,input,expected,mode); }
            catch (const exception &e) { fprintf(stderr,"%s\n",e.what()); }
            break;
        }
    }
    throw runtime_error("No usable Vulkan GPU");
} catch (const exception &e) {
    fprintf(stderr,"%s. BGR24.\n",e.what());
    return 1;
}
