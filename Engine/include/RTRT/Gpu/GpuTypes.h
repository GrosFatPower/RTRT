#ifndef _RTRT_Gpu_GpuTypes_
#define _RTRT_Gpu_GpuTypes_

#include "RTRT/Core/Handle.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT
{
namespace Gpu
{

// ----------------------------------------------------------------------------
// Typed GPU Resource Handles
// ----------------------------------------------------------------------------

struct BufferTag {};
struct TextureTag {};
struct SamplerTag {};
struct PipelineTag {};
struct AccelStructTag {};

using BufferHandle      = Core::Handle<BufferTag>;
using TextureHandle     = Core::Handle<TextureTag>;
using SamplerHandle     = Core::Handle<SamplerTag>;
using PipelineHandle    = Core::Handle<PipelineTag>;
using AccelStructHandle = Core::Handle<AccelStructTag>;

// ----------------------------------------------------------------------------
// Formats, Usage Flags, and States
// ----------------------------------------------------------------------------

enum class Format : uint16_t
{
  Undefined = 0,
  R8Unorm,
  RG8Unorm,
  RGBA8Unorm,
  RGBA8Srgb,
  BGRA8Unorm,
  BGRA8Srgb,
  R16Float,
  RG16Float,
  RGBA16Float,
  R32Float,
  RG32Float,
  RGBA32Float,
  R32Uint,
  D32Float,
  D24UnormS8Uint
};

enum class BufferUsage : uint32_t
{
  None               = 0u,
  Vertex             = 1u << 0,
  Index              = 1u << 1,
  Uniform            = 1u << 2,
  Storage            = 1u << 3,
  Indirect           = 1u << 4,
  TransferSrc        = 1u << 5,
  TransferDst        = 1u << 6,
  ShaderDeviceAddress = 1u << 7,
  AccelStructInput   = 1u << 8,
  AccelStructStorage = 1u << 9,
  ShaderBindingTable = 1u << 10
};

inline BufferUsage operator|( BufferUsage iA, BufferUsage iB )
{
  return static_cast<BufferUsage>(static_cast<uint32_t>(iA) | static_cast<uint32_t>(iB));
}

inline BufferUsage operator&( BufferUsage iA, BufferUsage iB )
{
  return static_cast<BufferUsage>(static_cast<uint32_t>(iA) & static_cast<uint32_t>(iB));
}

inline bool HasFlag( BufferUsage iValue, BufferUsage iFlag )
{
  return ( static_cast<uint32_t>(iValue) & static_cast<uint32_t>(iFlag) ) != 0u;
}

enum class MemoryUsage : uint8_t
{
  GpuOnly = 0,
  CpuToGpu,
  GpuToCpu
};

enum class TextureUsage : uint32_t
{
  None                   = 0u,
  Sampled                = 1u << 0,
  Storage                = 1u << 1,
  ColorAttachment        = 1u << 2,
  DepthStencilAttachment = 1u << 3,
  TransferSrc            = 1u << 4,
  TransferDst            = 1u << 5
};

inline TextureUsage operator|( TextureUsage iA, TextureUsage iB )
{
  return static_cast<TextureUsage>(static_cast<uint32_t>(iA) | static_cast<uint32_t>(iB));
}

inline TextureUsage operator&( TextureUsage iA, TextureUsage iB )
{
  return static_cast<TextureUsage>(static_cast<uint32_t>(iA) & static_cast<uint32_t>(iB));
}

inline bool HasFlag( TextureUsage iValue, TextureUsage iFlag )
{
  return ( static_cast<uint32_t>(iValue) & static_cast<uint32_t>(iFlag) ) != 0u;
}

enum class ResourceState : uint8_t
{
  Undefined = 0,
  General,
  TransferSrc,
  TransferDst,
  ShaderRead,
  StorageReadWrite,
  ColorAttachment,
  DepthStencilRead,
  DepthStencilWrite,
  IndirectArgument,
  Present
};

enum class FilterMode : uint8_t
{
  Nearest = 0,
  Linear
};

enum class AddressMode : uint8_t
{
  Repeat = 0,
  MirroredRepeat,
  ClampToEdge
};

enum class CullMode : uint8_t
{
  None = 0,
  Front,
  Back
};

enum class CompareOp : uint8_t
{
  Never = 0,
  Less,
  Equal,
  LessOrEqual,
  Greater,
  NotEqual,
  GreaterOrEqual,
  Always
};

enum class BlendMode : uint8_t
{
  None = 0,
  AlphaBlend,
  Additive,
  PremultipliedAlpha
};

enum class LoadOp : uint8_t
{
  Load = 0,
  Clear,
  DontCare
};

enum class StoreOp : uint8_t
{
  Store = 0,
  DontCare
};

// ----------------------------------------------------------------------------
// Resource & Pipeline Descriptors
// ----------------------------------------------------------------------------

struct BufferDesc
{
  uint64_t    _Size        = 0;
  BufferUsage _Usage       = BufferUsage::Storage;
  MemoryUsage _MemoryUsage = MemoryUsage::GpuOnly;
  std::string _DebugName;
};

struct TextureDesc
{
  uint32_t     _Width       = 1;
  uint32_t     _Height      = 1;
  uint32_t     _Depth       = 1;
  uint32_t     _MipLevels   = 1;
  uint32_t     _ArrayLayers = 1;
  Format       _Format      = Format::RGBA8Unorm;
  TextureUsage _Usage       = TextureUsage::Sampled | TextureUsage::TransferDst;
  std::string  _DebugName;
};

struct SamplerDesc
{
  FilterMode  _MinFilter     = FilterMode::Linear;
  FilterMode  _MagFilter     = FilterMode::Linear;
  FilterMode  _MipFilter     = FilterMode::Linear;
  AddressMode _AddressU      = AddressMode::Repeat;
  AddressMode _AddressV      = AddressMode::Repeat;
  AddressMode _AddressW      = AddressMode::Repeat;
  float       _MaxAnisotropy = 1.0f;
  std::string _DebugName;
};

enum class ShaderBinaryFormat : uint8_t
{
  Spirv = 0,
  MetalSource
};

enum class GpuBackendApi : uint8_t
{
  None = 0,
  Vulkan,
  Metal
};

struct ShaderBlob
{
  static constexpr uint32_t kInvalidBufferIndex = 0xFFFFFFFFu;

  ShaderBinaryFormat    _Format                  = ShaderBinaryFormat::Spirv;
  std::vector<uint32_t> _Spirv;
  std::string           _MetalSource;
  std::string           _EntryPoint              = "main";
  uint32_t              _ThreadgroupSize[3]      = { 1u, 1u, 1u };
  uint32_t              _BindlessBufferIndex     = kInvalidBufferIndex;
  uint32_t              _PushConstantBufferIndex = kInvalidBufferIndex;

  bool IsValid() const
  {
    return ( _Format == ShaderBinaryFormat::MetalSource )
      ? !_MetalSource.empty()
      : !_Spirv.empty();
  }
};

struct ComputePipelineDesc
{
  ShaderBlob            _Shader;
  std::vector<uint32_t> _Spirv;
  std::string           _EntryPoint       = "main";
  uint32_t              _PushConstantSize = 0;
  bool                  _UseBindlessSet   = true;
  std::string           _DebugName;
};

struct GraphicsPipelineDesc
{
  ShaderBlob            _VertexShader;
  ShaderBlob            _FragmentShader;
  std::vector<uint32_t> _VertexSpirv;
  std::vector<uint32_t> _FragmentSpirv;
  std::string           _VertexEntryPoint   = "main";
  std::string           _FragmentEntryPoint = "main";
  std::vector<Format>   _ColorFormats;
  Format                _DepthFormat        = Format::Undefined;
  CullMode              _CullMode           = CullMode::Back;
  bool                  _DepthTestEnable    = false;
  bool                  _DepthWriteEnable   = false;
  CompareOp             _DepthCompareOp     = CompareOp::LessOrEqual;
  BlendMode             _BlendMode          = BlendMode::None;
  uint8_t               _ColorWriteMask     = 0x0Fu; // bit 0: R, bit 1: G, bit 2: B, bit 3: A
  uint32_t              _PushConstantSize   = 0;
  bool                  _UseBindlessSet     = true;
  std::string           _DebugName;
};

struct RenderPassColorAttachment
{
  TextureHandle _Texture;
  LoadOp        _LoadOp     = LoadOp::Clear;
  StoreOp       _StoreOp    = StoreOp::Store;
  float         _ClearColor[4] = { 0.f, 0.f, 0.f, 1.f };
};

struct RenderPassDepthAttachment
{
  TextureHandle _Texture;
  LoadOp        _LoadOp       = LoadOp::Clear;
  StoreOp       _StoreOp      = StoreOp::Store;
  float         _ClearDepth   = 1.0f;
  uint32_t      _ClearStencil = 0u;
};

// ----------------------------------------------------------------------------
// Device Configuration & Capabilities
// ----------------------------------------------------------------------------

struct DeviceCreateInfo
{
  std::string                _AppName          = "RTRT";
  bool                       _Headless         = false;
  bool                       _EnableValidation = false;
  bool                       _PreferDiscreteGpu = true;
  bool                       _EnableDlss       = false;
  std::vector<const char *>  _InstanceExtensions;
};

struct DeviceFeatures
{
  GpuBackendApi _BackendApi            = GpuBackendApi::None;
  std::string   _DeviceName;
  uint32_t    _ApiVersionMajor        = 0;
  uint32_t    _ApiVersionMinor        = 0;
  uint32_t    _ApiVersionPatch        = 0;
  bool        _HasDynamicRendering    = false;
  bool        _HasSynchronization2    = false;
  bool        _HasTimelineSemaphore   = false;
  bool        _HasBufferDeviceAddress = false;
  bool        _HasDescriptorIndexing  = false;
  bool        _HasAccelerationStructure = false;
  bool        _HasHardwareRayQuery    = false;
  bool        _HasDlssSr              = false;
  bool        _HasDlssRr              = false;
  uint32_t    _MaxBindlessTextures    = 0;
  uint32_t    _MaxBindlessSamplers    = 0;
  float       _TimestampPeriodNs      = 1.0f;
};

} // namespace Gpu
} // namespace RTRT

#endif // _RTRT_Gpu_GpuTypes_
