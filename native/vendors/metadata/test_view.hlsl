// Deliberately different layouts. Offsets must come from reflection.
#ifdef TEST_DXIL
#define M column_major
cbuffer View : register(b5,space1) {
    float4 spare[3];
#else
#define M row_major
cbuffer View : register(b3) {
    float4 spare[1];
#endif
    M float4x4 View_ViewToClip;
    M float4x4 View_ViewToClipNoAA;
    M float4x4 View_ClipToPrevClip;
    M float4x4 View_ClipToPrevClipWithAA;
    float4 View_TemporalAAJitter;
#ifdef TEST_RECT_SPLIT
    float4 View_ViewRectMin;
    float4 View_ViewSizeAndInvSize;
#else
    uint4 View_ViewRectMinAndSize;
#endif
    uint View_FrameNumber;
};
float4 main(float4 at:SV_Position):SV_Target {
    return mul(at,View_ViewToClip+View_ViewToClipNoAA+View_ClipToPrevClip+
               View_ClipToPrevClipWithAA)+View_TemporalAAJitter+
#ifdef TEST_RECT_SPLIT
           View_ViewRectMin+View_ViewSizeAndInvSize+
#else
           float4(View_ViewRectMinAndSize)+
#endif
           float(View_FrameNumber)+spare[0];
}
