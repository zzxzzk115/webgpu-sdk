// Smoke check of the Dawn build: on each backend named on the command line, request that backend's adapter, create
// a device, and
// - run a compute shader whose constants come from an undecorated `var<uniform>` given a binding before compilation,
//   bound with a dynamic offset (how VRI emulates push constants on WebGPU), and read the result back;
// - draw a triangle with a vertex + fragment pipeline (FXC on D3D12) over a cleared target and read pixels back.
// The WGSL is VRI's (github.com/zzxzzk115/VRI, MIT): shaders/tests/compute_push.slang and
// shaders/common/triangle.slang, compiled by Slang 2026.11.
//
// usage: dawn_smoke <d3d12|vulkan|metal>...
// exit code: 0 = every named backend passed, 1 = otherwise (an adapter missing counts as a failure).
#include <webgpu/webgpu.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
    const char g_computePushWgsl[] = R"WGSL(
@binding(0) @group(0) var<storage, read_write> uOut_0 : array<u32>;

struct Parameters_std430_0
{
    @align(4) base_0 : u32,
};

var<uniform> uParameters_0 : Parameters_std430_0;
@compute
@workgroup_size(64, 1, 1)
fn computeMain(@builtin(global_invocation_id) tid_0 : vec3<u32>)
{
    var _S1 : u32 = tid_0.x;
    uOut_0[_S1] = _S1 + uParameters_0.base_0;
    return;
}


)WGSL";

    const char g_triangleWgsl[] = R"WGSL(
const kColors_0 : array<vec3<f32>, i32(3)> = array<vec3<f32>, i32(3)>( vec3<f32>(1.0f, 0.0f, 0.0f), vec3<f32>(0.0f, 1.0f, 0.0f), vec3<f32>(0.0f, 0.0f, 1.0f) );
const kPositions_0 : array<vec2<f32>, i32(3)> = array<vec2<f32>, i32(3)>( vec2<f32>(0.0f, -0.5f), vec2<f32>(0.5f, 0.5f), vec2<f32>(-0.5f, 0.5f) );
struct VSOutput_0
{
    @builtin(position) position_0 : vec4<f32>,
    @location(0) color_0 : vec3<f32>,
};

@vertex
fn vertexMain(@builtin(vertex_index) vid_0 : u32) -> VSOutput_0
{
    var o_0 : VSOutput_0;
    o_0.position_0 = vec4<f32>(kPositions_0[vid_0], 0.0f, 1.0f);
    o_0.color_0 = kColors_0[vid_0];
    return o_0;
}

struct pixelOutput_0
{
    @location(0) output_0 : vec4<f32>,
};

struct pixelInput_0
{
    @location(0) color_1 : vec3<f32>,
};

@fragment
fn fragmentMain( _S1 : pixelInput_0, @builtin(position) position_1 : vec4<f32>) -> pixelOutput_0
{
    var _S2 : pixelOutput_0 = pixelOutput_0( vec4<f32>(1.0f, 0.0f, 0.0f, 1.0f) );
    return _S2;
}


)WGSL";

    int g_errors = 0;

    WGPUStringView SV(const char* s) { return WGPUStringView {s, WGPU_STRLEN}; }

    void Print(const char* prefix, WGPUStringView m)
    {
        std::printf("%s%.*s\n", prefix, static_cast<int>(m.length == WGPU_STRLEN ? std::strlen(m.data) : m.length),
                    m.data ? m.data : "");
    }

    // VRI's InjectPushBinding: decorate the one undecorated var<uniform> with the reserved group.
    std::string InjectPushBinding(const char* wgsl, uint32_t group)
    {
        std::string       s(wgsl);
        const std::string needle = "var<uniform>";
        for (size_t pos = s.find(needle); pos != std::string::npos; pos = s.find(needle, pos))
        {
            const size_t nl        = s.rfind('\n', pos);
            const size_t lineStart = (nl == std::string::npos) ? 0 : nl + 1;
            if (s.find("@binding", lineStart) >= pos)
            {
                const std::string dec = "@group(" + std::to_string(group) + ") @binding(0) ";
                s.insert(pos, dec);
                pos += dec.size() + needle.size();
            }
            else
                pos += needle.size();
        }
        return s;
    }

    void Wait(WGPUInstance instance, WGPUFuture future)
    {
        WGPUFutureWaitInfo info = WGPU_FUTURE_WAIT_INFO_INIT;
        info.future             = future;
        wgpuInstanceWaitAny(instance, 1, &info, UINT64_MAX);
    }

    // A vertex + fragment pipeline (FXC on D3D12) drawing VRI's red triangle over a blue clear, read back.
    bool Render(WGPUInstance instance, WGPUDevice device, WGPUQueue queue)
    {
        constexpr uint32_t   kSize = 64;
        WGPUShaderSourceWGSL src   = WGPU_SHADER_SOURCE_WGSL_INIT;
        src.code                   = SV(g_triangleWgsl);
        WGPUShaderModuleDescriptor smd = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
        smd.nextInChain                = &src.chain;
        WGPUShaderModule module        = wgpuDeviceCreateShaderModule(device, &smd);

        WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
        target.format               = WGPUTextureFormat_RGBA8Unorm;
        WGPUFragmentState fs        = WGPU_FRAGMENT_STATE_INIT;
        fs.module                   = module;
        fs.entryPoint               = SV("fragmentMain");
        fs.targetCount              = 1;
        fs.targets                  = &target;
        WGPURenderPipelineDescriptor rpd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
        rpd.vertex.module                = module;
        rpd.vertex.entryPoint            = SV("vertexMain");
        rpd.fragment                     = &fs;
        WGPURenderPipeline pipeline      = wgpuDeviceCreateRenderPipeline(device, &rpd);

        WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
        td.size                  = {kSize, kSize, 1};
        td.format                = WGPUTextureFormat_RGBA8Unorm;
        td.usage                 = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
        WGPUTexture     texture  = wgpuDeviceCreateTexture(device, &td);
        WGPUTextureView view     = wgpuTextureCreateView(texture, nullptr);
        WGPUBufferDescriptor bd  = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.size                  = 256 * kSize;
        bd.usage                 = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
        WGPUBuffer readback      = wgpuDeviceCreateBuffer(device, &bd);

        WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        ca.view                          = view;
        ca.loadOp                        = WGPULoadOp_Clear;
        ca.storeOp                       = WGPUStoreOp_Store;
        ca.clearValue                    = {0.0, 0.0, 1.0, 1.0};
        WGPURenderPassDescriptor rp      = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        rp.colorAttachmentCount          = 1;
        rp.colorAttachments              = &ca;
        WGPUCommandEncoder    enc        = wgpuDeviceCreateCommandEncoder(device, nullptr);
        WGPURenderPassEncoder pass       = wgpuCommandEncoderBeginRenderPass(enc, &rp);
        wgpuRenderPassEncoderSetPipeline(pass, pipeline);
        wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
        wgpuRenderPassEncoderEnd(pass);
        WGPUTexelCopyTextureInfo srcCopy = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        srcCopy.texture                  = texture;
        WGPUTexelCopyBufferInfo dstCopy  = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        dstCopy.buffer                   = readback;
        dstCopy.layout.bytesPerRow       = 256;
        dstCopy.layout.rowsPerImage      = kSize;
        const WGPUExtent3D extent        = {kSize, kSize, 1};
        wgpuCommandEncoderCopyTextureToBuffer(enc, &srcCopy, &dstCopy, &extent);
        WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
        wgpuQueueSubmit(queue, 1, &cb);

        bool                      mapped = false;
        WGPUBufferMapCallbackInfo mcb    = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        mcb.mode                         = WGPUCallbackMode_WaitAnyOnly;
        mcb.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* ud, void*) {
            *static_cast<bool*>(ud) = status == WGPUMapAsyncStatus_Success;
        };
        mcb.userdata1 = &mapped;
        Wait(instance, wgpuBufferMapAsync(readback, WGPUMapMode_Read, 0, 256 * kSize, mcb));
        bool ok = false;
        if (mapped)
        {
            const auto* px     = static_cast<const uint8_t*>(wgpuBufferGetConstMappedRange(readback, 0, 256 * kSize));
            const uint8_t* c   = px + 32 * 256 + 32 * 4;
            const uint8_t* k   = px;
            std::printf("  render: center=%u,%u,%u,%u corner=%u,%u,%u,%u\n", c[0], c[1], c[2], c[3], k[0], k[1], k[2],
                        k[3]);
            ok = c[0] == 255 && c[1] == 0 && c[2] == 0 && k[0] == 0 && k[1] == 0 && k[2] == 255;
            wgpuBufferUnmap(readback);
        }
        wgpuCommandBufferRelease(cb);
        wgpuRenderPassEncoderRelease(pass);
        wgpuCommandEncoderRelease(enc);
        wgpuBufferRelease(readback);
        wgpuTextureViewRelease(view);
        wgpuTextureRelease(texture);
        wgpuRenderPipelineRelease(pipeline);
        wgpuShaderModuleRelease(module);
        return ok;
    }

    bool Run(WGPUInstance instance, WGPUBackendType backend, const char* name)
    {
        std::printf("== %s\n", name);
        WGPURequestAdapterOptions opts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
        opts.backendType               = backend;
        opts.powerPreference           = WGPUPowerPreference_HighPerformance;
        WGPUAdapter                    adapter = nullptr;
        WGPURequestAdapterCallbackInfo acb     = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
        acb.mode                               = WGPUCallbackMode_WaitAnyOnly;
        acb.callback = [](WGPURequestAdapterStatus status, WGPUAdapter a, WGPUStringView message, void* ud, void*) {
            if (status == WGPURequestAdapterStatus_Success)
                *static_cast<WGPUAdapter*>(ud) = a;
            else
                Print("  adapter request failed: ", message);
        };
        acb.userdata1 = &adapter;
        Wait(instance, wgpuInstanceRequestAdapter(instance, &opts, acb));
        if (!adapter)
            return false;
        WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
        wgpuAdapterGetInfo(adapter, &info);
        Print("  adapter: ", info.device);
        std::printf("  backendType=%d adapterType=%d\n", static_cast<int>(info.backendType),
                    static_cast<int>(info.adapterType));
        const bool rightBackend = info.backendType == backend;
        wgpuAdapterInfoFreeMembers(info);

        WGPUDeviceDescriptor dd                  = WGPU_DEVICE_DESCRIPTOR_INIT;
        dd.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType, WGPUStringView message, void*,
                                                     void*) {
            ++g_errors;
            Print("  uncaptured error: ", message);
        };
        // Releasing the device at the end loses it as Destroyed; any other loss is a failure.
        dd.deviceLostCallbackInfo.mode     = WGPUCallbackMode_AllowSpontaneous;
        dd.deviceLostCallbackInfo.callback = [](WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView message,
                                                void*, void*) {
            if (reason == WGPUDeviceLostReason_Destroyed || reason == WGPUDeviceLostReason_CallbackCancelled)
                return;
            ++g_errors;
            Print("  device lost: ", message);
        };
        WGPUDevice                    device = nullptr;
        WGPURequestDeviceCallbackInfo dcb    = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
        dcb.mode                             = WGPUCallbackMode_WaitAnyOnly;
        dcb.callback = [](WGPURequestDeviceStatus status, WGPUDevice d, WGPUStringView message, void* ud, void*) {
            if (status == WGPURequestDeviceStatus_Success)
                *static_cast<WGPUDevice*>(ud) = d;
            else
                Print("  device request failed: ", message);
        };
        dcb.userdata1 = &device;
        Wait(instance, wgpuAdapterRequestDevice(adapter, &dd, dcb));
        if (!device)
            return false;
        WGPUQueue queue = wgpuDeviceGetQueue(device);

        const std::string    wgsl = InjectPushBinding(g_computePushWgsl, 1);
        WGPUShaderSourceWGSL src  = WGPU_SHADER_SOURCE_WGSL_INIT;
        src.code                  = SV(wgsl.c_str());
        WGPUShaderModuleDescriptor smd = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
        smd.nextInChain                = &src.chain;
        WGPUShaderModule module        = wgpuDeviceCreateShaderModule(device, &smd);
        int              messages      = 0;
        WGPUCompilationInfoCallbackInfo ccb = WGPU_COMPILATION_INFO_CALLBACK_INFO_INIT;
        ccb.mode                            = WGPUCallbackMode_WaitAnyOnly;
        ccb.callback = [](WGPUCompilationInfoRequestStatus, WGPUCompilationInfo const* ci, void* ud, void*) {
            for (size_t i = 0; ci && i < ci->messageCount; ++i)
            {
                ++*static_cast<int*>(ud);
                Print("  compilation message: ", ci->messages[i].message);
            }
        };
        ccb.userdata1 = &messages;
        Wait(instance, wgpuShaderModuleGetCompilationInfo(module, ccb));

        WGPUBindGroupLayoutEntry e0   = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e0.binding                    = 0;
        e0.visibility                 = WGPUShaderStage_Compute;
        e0.buffer.type                = WGPUBufferBindingType_Storage;
        WGPUBindGroupLayoutDescriptor l0 = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        l0.entryCount                    = 1;
        l0.entries                       = &e0;
        WGPUBindGroupLayoutEntry e1      = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e1.binding                       = 0;
        e1.visibility                    = WGPUShaderStage_Compute;
        e1.buffer.type                   = WGPUBufferBindingType_Uniform;
        e1.buffer.hasDynamicOffset       = 1;
        WGPUBindGroupLayoutDescriptor l1 = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        l1.entryCount                    = 1;
        l1.entries                       = &e1;
        WGPUBindGroupLayout bgls[2] = {wgpuDeviceCreateBindGroupLayout(device, &l0),
                                       wgpuDeviceCreateBindGroupLayout(device, &l1)};
        WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
        pld.bindGroupLayoutCount         = 2;
        pld.bindGroupLayouts             = bgls;
        WGPUPipelineLayout layout        = wgpuDeviceCreatePipelineLayout(device, &pld);
        WGPUComputePipelineDescriptor cpd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        cpd.layout                        = layout;
        cpd.compute.module                = module;
        cpd.compute.entryPoint            = SV("computeMain");
        WGPUComputePipeline pipeline      = wgpuDeviceCreateComputePipeline(device, &cpd);

        constexpr uint32_t kCount = 64;
        WGPUBufferDescriptor bd   = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.size                   = kCount * 4;
        bd.usage                  = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc;
        WGPUBuffer out            = wgpuDeviceCreateBuffer(device, &bd);
        bd.usage                  = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
        WGPUBuffer readback       = wgpuDeviceCreateBuffer(device, &bd);
        bd.size                   = 512;
        bd.usage                  = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
        WGPUBuffer push           = wgpuDeviceCreateBuffer(device, &bd);
        const uint32_t base       = 1000;
        wgpuQueueWriteBuffer(queue, push, 256, &base, 4); // the second 256-byte slot, as VRI's ring uses

        WGPUBindGroupEntry g0e = WGPU_BIND_GROUP_ENTRY_INIT;
        g0e.binding            = 0;
        g0e.buffer             = out;
        g0e.size               = kCount * 4;
        WGPUBindGroupDescriptor g0 = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        g0.layout                  = bgls[0];
        g0.entryCount              = 1;
        g0.entries                 = &g0e;
        WGPUBindGroupEntry g1e     = WGPU_BIND_GROUP_ENTRY_INIT;
        g1e.binding                = 0;
        g1e.buffer                 = push;
        g1e.size                   = 256;
        WGPUBindGroupDescriptor g1 = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        g1.layout                  = bgls[1];
        g1.entryCount              = 1;
        g1.entries                 = &g1e;
        WGPUBindGroup group0       = wgpuDeviceCreateBindGroup(device, &g0);
        WGPUBindGroup group1       = wgpuDeviceCreateBindGroup(device, &g1);

        WGPUCommandEncoder    enc  = wgpuDeviceCreateCommandEncoder(device, nullptr);
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, nullptr);
        wgpuComputePassEncoderSetPipeline(pass, pipeline);
        wgpuComputePassEncoderSetBindGroup(pass, 0, group0, 0, nullptr);
        const uint32_t dynamicOffset = 256;
        wgpuComputePassEncoderSetBindGroup(pass, 1, group1, 1, &dynamicOffset);
        wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
        wgpuComputePassEncoderEnd(pass);
        wgpuCommandEncoderCopyBufferToBuffer(enc, out, 0, readback, 0, kCount * 4);
        WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
        wgpuQueueSubmit(queue, 1, &cb);

        bool                      mapped = false;
        WGPUBufferMapCallbackInfo mcb    = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        mcb.mode                         = WGPUCallbackMode_WaitAnyOnly;
        mcb.callback = [](WGPUMapAsyncStatus status, WGPUStringView message, void* ud, void*) {
            *static_cast<bool*>(ud) = status == WGPUMapAsyncStatus_Success;
            if (status != WGPUMapAsyncStatus_Success)
                Print("  map failed: ", message);
        };
        mcb.userdata1 = &mapped;
        Wait(instance, wgpuBufferMapAsync(readback, WGPUMapMode_Read, 0, kCount * 4, mcb));
        int wrong = -1;
        if (mapped)
        {
            const auto* v = static_cast<const uint32_t*>(wgpuBufferGetConstMappedRange(readback, 0, kCount * 4));
            wrong         = 0;
            for (uint32_t i = 0; i < kCount; ++i)
                wrong += v[i] != i + base;
            std::printf("  out[0]=%u out[63]=%u\n", v[0], v[63]);
            wgpuBufferUnmap(readback);
        }
        std::printf("  backend matches=%d compilation messages=%d wrong values=%d uncaptured errors=%d\n", rightBackend,
                    messages, wrong, g_errors);
        const bool rendered = Render(instance, device, queue);
        std::printf("  render readback %s, uncaptured errors=%d\n", rendered ? "ok" : "FAILED", g_errors);
        const bool ok = rightBackend && messages == 0 && wrong == 0 && rendered && g_errors == 0;

        wgpuCommandBufferRelease(cb);
        wgpuComputePassEncoderRelease(pass);
        wgpuCommandEncoderRelease(enc);
        wgpuBindGroupRelease(group1);
        wgpuBindGroupRelease(group0);
        wgpuBufferRelease(push);
        wgpuBufferRelease(readback);
        wgpuBufferRelease(out);
        wgpuComputePipelineRelease(pipeline);
        wgpuPipelineLayoutRelease(layout);
        wgpuBindGroupLayoutRelease(bgls[1]);
        wgpuBindGroupLayoutRelease(bgls[0]);
        wgpuShaderModuleRelease(module);
        wgpuQueueRelease(queue);
        wgpuDeviceRelease(device);
        wgpuAdapterRelease(adapter);
        std::printf("  %s\n", ok ? "PASS" : "FAIL");
        return ok;
    }
} // namespace


int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: dawn_smoke <d3d12|vulkan|metal>...\n");
        return 1;
    }
    const WGPUInstanceFeatureName timedWait = WGPUInstanceFeatureName_TimedWaitAny;
    WGPUInstanceDescriptor        id        = WGPU_INSTANCE_DESCRIPTOR_INIT;
    id.requiredFeatureCount                 = 1;
    id.requiredFeatures                     = &timedWait;
    WGPUInstance instance                   = wgpuCreateInstance(&id);
    if (!instance)
    {
        std::printf("wgpuCreateInstance failed\n");
        return 1;
    }
    bool pass = true;
    for (int i = 1; i < argc; ++i)
    {
        WGPUBackendType backend = WGPUBackendType_Undefined;
        if (std::strcmp(argv[i], "d3d12") == 0)
            backend = WGPUBackendType_D3D12;
        else if (std::strcmp(argv[i], "vulkan") == 0)
            backend = WGPUBackendType_Vulkan;
        else if (std::strcmp(argv[i], "metal") == 0)
            backend = WGPUBackendType_Metal;
        else
        {
            std::printf("unknown backend '%s'\n", argv[i]);
            pass = false;
            continue;
        }
        g_errors = 0;
        pass     = Run(instance, backend, argv[i]) && pass;
    }
    wgpuInstanceRelease(instance);
    std::printf("RESULT: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
