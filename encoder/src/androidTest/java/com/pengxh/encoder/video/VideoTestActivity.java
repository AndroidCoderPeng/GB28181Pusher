package com.pengxh.encoder.video;

import android.app.Activity;
import android.os.Bundle;
import android.view.TextureView;

public class VideoTestActivity extends Activity {
    public TextureView textureView;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        textureView = new TextureView(this);
        setContentView(textureView);
    }
}
