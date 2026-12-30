// The unrelated cbuffer must never influence view binding selection.
cbuffer Unrelated : register(b3) { float4 color; };
#ifdef NESTED
struct Camera {
#else
cbuffer Arbitrary_Name : register(b7,space3) {
#endif
    float4 unrelated[5];
    row_major float4x4 View_ViewToClip;
    row_major float4x4 View_ViewToClipNoAA;
    row_major float4x4 View_ClipToPrevClip;
    row_major float4x4 View_ClipToPrevClipWithAA;
    float4 View_TemporalAAJitter;
#ifndef PARTIAL
    float4 View_ViewRectMin;
    float4 View_ViewSizeAndInvSize;
#endif
    uint4 View_ViewRectMinAndSize;
#ifdef WRONG
    int View_FrameNumber;
#else
    uint View_FrameNumber;
#endif
};
#ifdef NESTED
cbuffer View : register(b7,space3) { Camera object; };
#endif
#ifdef DUPLICATE
cbuffer Second : register(b11,space1) {
    float4x4 ViewToClip;
    float4x4 ViewToClipNoAA;
    float4x4 ClipToPrevClip;
    float4x4 ClipToPrevClipWithAA;
    float4 TemporalAAJitter;
    float4 ViewRectMin;
    float4 ViewSizeAndInvSize;
    uint4 ViewRectMinAndSize;
    uint FrameNumber;
};
#endif
float4 main(float4 at:SV_Position):SV_Target {
    float4 result=color;
#ifdef NESTED
    result+=mul(at,object.View_ClipToPrevClip)+object.View_TemporalAAJitter;
#else
    result+=mul(at,View_ClipToPrevClip)+View_TemporalAAJitter;
#endif
#ifdef DUPLICATE
    result+=TemporalAAJitter;
#endif
    return result;
}
