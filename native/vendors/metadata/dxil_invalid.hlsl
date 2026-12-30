// Deliberate incompatibilities. Diagnostic fields must survive rejection.
#ifdef NESTED
struct Camera {
    float4x4 ClipToPrevClip;
    float4 TemporalAAJitter;
};
cbuffer View : register(b7,space3) { Camera object; };
float4 main(float4 at:SV_Position):SV_Target {
    return mul(at,object.ClipToPrevClip)+object.TemporalAAJitter;
}
#else
cbuffer View : register(b6,space2) {
    float4 View_TemporalAAJitter;
    float4 View_ViewRectMinAndSize;
    int View_FrameNumber;
};
float4 main(float4 at:SV_Position):SV_Target {
    return at+View_TemporalAAJitter+View_ViewRectMinAndSize+View_FrameNumber;
}
#endif
