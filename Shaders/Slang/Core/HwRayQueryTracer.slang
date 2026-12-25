// Hardware Ray Query implementation of IRayTracer (VK_KHR_ray_query / SPIR-V 1.6)

module HwRayQueryTracer;

import RayTracing;

public struct HwRayQueryTracer : IRayTracer
{
  public RaytracingAccelerationStructure _Tlas;

  public __init( RaytracingAccelerationStructure iTlas )
  {
    _Tlas = iTlas;
  }

  public RayHit TraceClosest( Ray iRay, uint iMask )
  {
    RayDesc desc;
    desc.Origin    = iRay._Origin;
    desc.TMin      = iRay._TMin;
    desc.Direction = iRay._Direction;
    desc.TMax      = iRay._TMax;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(_Tlas, RAY_FLAG_FORCE_OPAQUE, iMask, desc);
    while ( q.Proceed() )
    {
    }

    if ( q.CommittedStatus() == COMMITTED_TRIANGLE_HIT )
    {
      RayHit h;
      h._Hit            = true;
      h._T              = q.CommittedRayT();
      h._InstanceIndex  = q.CommittedInstanceID();
      h._PrimitiveIndex = q.CommittedPrimitiveIndex();
      h._Barycentrics   = q.CommittedTriangleBarycentrics();
      return h;
    }

    return RayHit.Miss();
  }

  public bool TraceAnyHit( Ray iRay, uint iMask )
  {
    RayDesc desc;
    desc.Origin    = iRay._Origin;
    desc.TMin      = iRay._TMin;
    desc.Direction = iRay._Direction;
    desc.TMax      = iRay._TMax;

    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(_Tlas, RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, iMask, desc);
    while ( q.Proceed() )
    {
    }

    return ( q.CommittedStatus() == COMMITTED_TRIANGLE_HIT );
  }
};
