package com.pengxh.encoder.video.gl;

/**
 * 画面帧滤镜接口
 * 在相机帧纹理采样后、写入编码器前对画面做渲染处理（美颜/水印/旋转/贴纸等）。
 * <p>
 * 实现类的处理必须发生在 GL 线程（EglCore 所在线程）中。
 * </p>
 */
public interface EglRenderFilter {
    /**
     * 初始化滤镜（编译着色器、分配资源），在 GL 上下文就绪后调用一次。
     */
    void init();

    /**
     * 对一帧画面做处理。
     *
     * @param inputTexture    相机帧纹理 id（GL_TEXTURE_EXTERNAL_OES）
     * @param transformMatrix SurfaceTexture 的纹理变换矩阵
     * @param width           帧宽（像素）
     * @param height          帧高（像素）
     * @param ptsUs           时间戳（微秒）
     * @return 处理后的纹理 id（默认直通可直接返回 inputTexture）
     */
    int onDraw(int inputTexture, float[] transformMatrix, int width, int height, long ptsUs);

    /**
     * 释放滤镜资源。
     */
    void release();
}
