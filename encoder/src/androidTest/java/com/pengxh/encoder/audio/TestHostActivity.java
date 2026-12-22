package com.pengxh.encoder.audio;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;

public class TestHostActivity extends Activity {
    public volatile boolean denyRecordPermission = false;

    @Override
    public int checkSelfPermission(String permission) {
        if (denyRecordPermission && Manifest.permission.RECORD_AUDIO.equals(permission)) {
            return PackageManager.PERMISSION_DENIED;
        }
        return super.checkSelfPermission(permission);
    }
}
