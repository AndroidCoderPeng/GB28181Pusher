-keep class com.pengxh.media.SipParameter { <fields>; public <init>(...); }
-keep class com.pengxh.media.SipEventCallback { *; }
-keepclassmembers,allowoptimization class * implements com.pengxh.media.SipEventCallback {
    public void onEventReceived(int, java.lang.String);
    public void onAudioReceived(short[]);
    public void onRawAudioReceived(byte[], int);
}
