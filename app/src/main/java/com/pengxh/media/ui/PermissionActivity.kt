package com.pengxh.media.ui

import android.Manifest
import android.os.Build
import android.os.Bundle
import android.util.Log
import androidx.appcompat.app.AppCompatActivity
import com.pengxh.kt.lite.extensions.navigatePageTo
import pub.devrel.easypermissions.EasyPermissions
import kotlin.collections.toMutableList
import kotlin.collections.toTypedArray

class PermissionActivity : AppCompatActivity(), EasyPermissions.PermissionCallbacks {

    private val kTag = "PermissionActivity"
    private val requestPermissionCode = 1001
    private val basePermissions = arrayOf(
        Manifest.permission.CAMERA,
        Manifest.permission.RECORD_AUDIO
    )

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val permissions = basePermissions.toMutableList()
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            permissions.add(Manifest.permission.WRITE_EXTERNAL_STORAGE)
        }
        val requiredPermissions = permissions.toTypedArray()

        if (!EasyPermissions.hasPermissions(this, *requiredPermissions)) {
            EasyPermissions.requestPermissions(
                this,
                "请允许应用获取相关权限",
                requestPermissionCode,
                *requiredPermissions
            )
        } else {
            navigatePageTo<MainActivity>()
            finish()
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int, permissions: Array<out String?>, grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        EasyPermissions.onRequestPermissionsResult(requestCode, permissions, grantResults, this)
    }

    override fun onPermissionsGranted(requestCode: Int, perms: List<String?>) {
        val permissions = basePermissions.toMutableList()
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            permissions.add(Manifest.permission.WRITE_EXTERNAL_STORAGE)
        }
        var allGranted = true
        for (permission in permissions) {
            if (!perms.contains(permission)) {
                allGranted = false
                break
            }
        }

        if (allGranted) {
            navigatePageTo<MainActivity>()
            finish()
        }
    }

    override fun onPermissionsDenied(requestCode: Int, perms: List<String?>) {
        for (perm in perms) {
            Log.d(kTag, "onPermissionsDenied: $perm")
        }
    }
}
