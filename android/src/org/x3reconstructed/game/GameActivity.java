package org.x3reconstructed.game;

import android.content.SharedPreferences;
import android.graphics.Point;
import android.os.Build;
import org.libsdl.app.SDLActivity;

import java.io.File;

public final class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"c++_shared", "SDL3", "openal", "main"};
    }

    @Override
    protected String[] getArguments() {
        // SDL starts before immersive mode hides the system bars. Use the full
        // window bounds for the logical HUD while rendering controls at native size.
        Point size = new Point();
        if (Build.VERSION.SDK_INT >= 30) {
            android.graphics.Rect bounds = getWindowManager().getCurrentWindowMetrics().getBounds();
            size.set(bounds.width(), bounds.height());
        } else {
            getWindowManager().getDefaultDisplay().getRealSize(size);
        }
        SharedPreferences graphics = getSharedPreferences("graphics", MODE_PRIVATE);
        int mode = graphics.getInt("mode", 0);
        int height = mode == 1 ? Math.max(768, size.y) : 768;
        int width = Math.max(1024, Math.round(height * (float) size.x / Math.max(1, size.y)));
        nativeSetenv("X3_REDUCED_RENDERING", mode == 2 ? "1" : "0");
        nativeSetenv("X3_AA_MODE", Integer.toString(graphics.getInt("aa", 2)));
        nativeSetenv("X3_AF_MODE", Integer.toString(graphics.getInt("af", 3)));
        File files = getExternalFilesDir(null);
        if (files == null) {
            files = getFilesDir();
        }
        nativeSetenv("XDG_CONFIG_HOME", files.getAbsolutePath());
        SharedPreferences controls = getSharedPreferences("controls", MODE_PRIVATE);
        nativeSetenv("X3_TOUCH_SIZE", Integer.toString(controls.getInt("size", 100)));
        nativeSetenv("X3_TOUCH_SIDEBAR", controls.getBoolean("sidebar", true) ? "1" : "0");
        return new String[] {"-w", new File(files, "game").getAbsolutePath(),
                             "-game", getIntent().getStringExtra("edition"),
                             "-x", Integer.toString(width), "-y", Integer.toString(height),
                             "-fullscreen", "-skipintro", "-noruninbg"};
    }
}
