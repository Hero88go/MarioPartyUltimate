package org.mpu.ultimate;

import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.RelativeLayout;
import java.io.File;
import java.util.LinkedHashMap;
import java.util.Map;
import org.libsdl.app.SDL;
import org.libsdl.app.SDLActivity;

public final class Game extends SDLActivity {
    private Pad pad;
    private final Map<String, String> env = new LinkedHashMap<>();

    /** What the game reads from its environment, set between the libraries: its own reads it as it loads. */
    @Override public void loadLibraries() {
        for (String lib : getLibraries()) {
            SDL.loadLibrary(lib);
            if (lib.equals("curl")) for (Map.Entry<String, String> e : env.entrySet()) Web.setenv(e.getKey(), e.getValue());
        }
    }

    @Override protected String[] getLibraries() { return new String[] { "SDL2", "curl", "main" }; }
    @Override protected String[] getArguments() {
        String[] given = getIntent().getStringArrayExtra("args");
        return given == null ? new String[0] : given;
    }

    @Override protected void onCreate(Bundle state) {
        File program = Start.program(this), app = Start.app(this);
        env.put("MPU_PROGRAM_DIR", program.getPath());
        env.put("APP_FOLDER_PATH", app.getPath());
        env.put("HOME", getFilesDir().getPath());
        env.put("TMPDIR", getCacheDir().getPath());
        env.put("MPU_LOG_FILE", new File(app, "log.txt").getPath());
        String[] more = getIntent().getStringArrayExtra("env");  // tests: NAME=value
            if (more != null && (getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0)
                for (String m : more) { int at = m.indexOf('='); if (at > 0) env.put(m.substring(0, at), m.substring(at + 1)); }
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (mLayout != null) {
            pad = new Pad(this);
            mLayout.addView(pad, new RelativeLayout.LayoutParams(RelativeLayout.LayoutParams.MATCH_PARENT, RelativeLayout.LayoutParams.MATCH_PARENT));
        }
        full();
    }
    /** Always on its side: SDL lets a window that can change its size turn with the phone. */
    @Override public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }
    private void full() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    @Override public void onWindowFocusChanged(boolean has) { super.onWindowFocusChanged(has); if (has) full(); }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        if (pad != null && Pad.isController(e.getSource()) && e.getKeyCode() != KeyEvent.KEYCODE_BACK) pad.controllerUsed();
        return super.dispatchKeyEvent(e);
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (pad != null && Pad.isController(e.getSource()) && (Math.abs(e.getX()) > .4f || Math.abs(e.getY()) > .4f)) pad.controllerUsed();
        return super.dispatchGenericMotionEvent(e);
    }
}
