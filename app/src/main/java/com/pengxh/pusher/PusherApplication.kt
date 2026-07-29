package com.pengxh.pusher

import android.app.Application
import com.pengxh.kt.lite.utils.SaveKeyValues

class PusherApplication : Application() {
    companion object {
        private lateinit var application: PusherApplication

        fun get(): PusherApplication = application

        internal fun initApplication(app: PusherApplication) {
            application = app
        }
    }

    override fun onCreate() {
        super.onCreate()
        initApplication(this)
        SaveKeyValues.initSharedPreferences(this)
    }
}