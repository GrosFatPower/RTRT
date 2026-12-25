// 2D Radix-2 Butterfly IFFT Compute Shader
// Processes two complex channels packed in each float4 (xy and zw) in parallel.

struct OceanFftPush
{
  float4 * _TwiddleBuf;
  float4 * _InputBuf;
  float4 * _OutputBuf;
  int      _N;
  int      _Log2N;
  int      _Stage;
  int      _Direction; // 0 = horizontal, 1 = vertical
};

[[vk::push_constant]]
OceanFftPush gPush;

float2 ComplexMul( float2 a, float2 b )
{
  return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

[shader("compute")]
[numthreads(16, 16, 1)]
void CSMain( uint3 iDispatchId : SV_DispatchThreadID )
{
  int2 coord = int2(iDispatchId.xy);
  if ( ( coord.x >= gPush._N ) || ( coord.y >= gPush._N ) )
    return;

  int axisIdx = ( gPush._Direction == 0 ) ? coord.x : coord.y;
  float4 twiddle = gPush._TwiddleBuf[uint(axisIdx * gPush._Log2N + gPush._Stage)];
  float2 w = twiddle.xy;
  int idxA = int(twiddle.z + 0.5f);
  int idxB = int(twiddle.w + 0.5f);

  int2 coordA = ( gPush._Direction == 0 ) ? int2(idxA, coord.y) : int2(coord.x, idxA);
  int2 coordB = ( gPush._Direction == 0 ) ? int2(idxB, coord.y) : int2(coord.x, idxB);

  float4 p = gPush._InputBuf[uint(coordA.y * gPush._N + coordA.x)];
  float4 q = gPush._InputBuf[uint(coordB.y * gPush._N + coordB.x)];

  float2 res0 = p.xy + ComplexMul(w, q.xy);
  float2 res1 = p.zw + ComplexMul(w, q.zw);

  gPush._OutputBuf[uint(coord.y * gPush._N + coord.x)] = float4(res0, res1);
}
