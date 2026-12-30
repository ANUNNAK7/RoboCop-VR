#ifdef UB
struct Values {
#else
cbuffer Other : register(b7,space3) {
#endif
    row_major float4x4 View_ViewToClip;
    row_major float4x4 View_ViewToClipNoAA;
    row_major float4x4 View_ClipToPrevClip;
    row_major float4x4 View_ClipToPrevClipWithAA;
    float4 View_TemporalAAJitter;
    float4 View_ViewRectMin;
    float4 View_ViewSizeAndInvSize;
    uint4 View_ViewRectMinAndSize;
    uint View_FrameNumber;
    row_major float4x4 View_ViewToTranslatedWorld;
    column_major float4x4 View_TranslatedWorldToView;
    float3 View_ViewRight;
    float3 View_ViewUp;
    float3 View_ViewForward;
#ifdef UB
    float3 View_ViewOriginHigh;
    float3 View_ViewOriginLow;
    float3 View_RelativeWorldCameraOriginTO;
    float3 View_ViewTilePosition;
#else
    float3 View_RelativeWorldCameraOrigin;
    float3 View_ViewTilePosition;
    float4 spare[2];
#endif
    float3 View_WorldCameraMovementSinceLastFrame;
};
#ifdef UB
cbuffer View : register(b1) { Values object; };
float4 main(float4 at:SV_Position):SV_Target {return at+object.View_ViewToClip[0];}
#else
float4 main(float4 at:SV_Position):SV_Target {return at+View_ViewToClip[0];}
#endif
