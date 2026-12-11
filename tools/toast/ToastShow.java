package com.airxpadfix.toast;

import android.content.Context;
import android.content.ContextWrapper;
import android.os.Handler;
import android.os.Looper;
import android.widget.Toast;

/* Shell-identity toast for Android 14 via app_process (uid 2000).
 * Uses the documented ContextWrapper.getOpPackageName() override trick so
 * NotificationManagerService sees com.android.shell (owner of uid 2000)
 * instead of "android" (uid 1000), which would be rejected.
 * ActivityThread is reached by reflection to keep the build classpath minimal. */
public final class ToastShow {
    static final class ShellContext extends ContextWrapper {
        ShellContext(Context base) {
            super(base);
        }

        /* No @Override: this is a @hide API absent from the old android.jar
         * used at build time, but the signature matches the runtime framework
         * exactly so the override takes effect. */
        public String getOpPackageName() {
            return "com.android.shell";
        }
    }

    public static void main(String[] args) {
        Looper.prepareMainLooper();
        final String text = args.length > 0 ? args[0] : "AirXPadFix";
        try {
            Class<?> atClass = Class.forName("android.app.ActivityThread");
            Object at = atClass.getMethod("systemMain").invoke(null);
            Context systemContext = (Context) atClass.getMethod("getSystemContext").invoke(at);
            Context ctx = new ShellContext(systemContext);

            /* LENGTH_LONG ~3.5s on Android 14, close to the requested 3s. */
            Toast.makeText(ctx, text, Toast.LENGTH_LONG).show();

            new Handler(Looper.myLooper()).postDelayed(new Runnable() {
                public void run() {
                    System.exit(0);
                }
            }, 4000L);
            Looper.loop();
        } catch (Throwable t) {
            System.err.println("ToastShow error: " + t);
            t.printStackTrace();
        }
    }
}
