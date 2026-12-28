# Keep all JNI entry points and native host callbacks in com.falcon.launcher
-keep class com.falcon.launcher.NativeBridge {
    *;
}
-keep interface com.falcon.launcher.NativeBridge$HostCallbacks {
    *;
}
-keep interface com.falcon.launcher.NativeBridge$LauncherHostCallbacks {
    *;
}
-keep class * implements com.falcon.launcher.NativeBridge$HostCallbacks {
    *;
}
-keep class * implements com.falcon.launcher.NativeBridge$LauncherHostCallbacks {
    *;
}
-keepclassmembers class com.falcon.launcher.LauncherActivity$JsBridge {
    @android.webkit.JavascriptInterface <methods>;
}
-keepclassmembers class com.falcon.launcher.LauncherActivity$AndroidSettingsJsBridge {
    @android.webkit.JavascriptInterface <methods>;
}
