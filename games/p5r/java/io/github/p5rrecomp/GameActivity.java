package io.github.p5rrecomp;

import android.app.NativeActivity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.system.Os;
import android.util.Log;

/**
 * Thin NativeActivity subclass running in the isolated ":game" process.
 * Opens the persisted SAF .nsp/.xci file descriptor and populates NX_GAME_* / NX_KEYS
 * inside ":game" BEFORE super.onCreate() loads libp5r.so and starts android_main().
 */
public class GameActivity extends NativeActivity {
    static final String EXTRA_GAME_URI = "game_uri";
    static final String EXTRA_GAME_NAME = "game_name";
    static final String EXTRA_KEYS = "keys_path";
    static final String EXTRA_TITLE_KEYS = "title_keys_path";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        setupRuntimeEnvFromIntent(getIntent());
        super.onCreate(savedInstanceState);
    }

    private void setupRuntimeEnvFromIntent(Intent intent) {
        if (intent == null) return;
        String uriStr = intent.getStringExtra(EXTRA_GAME_URI);
        if (uriStr == null || uriStr.isEmpty()) return;
        try {
            ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(Uri.parse(uriStr), "r");
            if (pfd != null) {
                Os.setenv("NX_GAME_FD", String.valueOf(pfd.detachFd()), true);
            } else {
                Log.e("P5R-GAME", "openFileDescriptor returned null for game URI");
            }
            String gameName = intent.getStringExtra(EXTRA_GAME_NAME);
            if (gameName != null && !gameName.isEmpty()) {
                Os.setenv("NX_GAME_NAME", gameName, true);
            }
            String keysPath = intent.getStringExtra(EXTRA_KEYS);
            if (keysPath != null && !keysPath.isEmpty()) {
                Os.setenv("NX_KEYS", keysPath, true);
            }
            String titleKeysPath = intent.getStringExtra(EXTRA_TITLE_KEYS);
            if (titleKeysPath != null && !titleKeysPath.isEmpty()) {
                Os.setenv("NX_TITLE_KEYS", titleKeysPath, true);
            }
        } catch (Throwable t) {
            Log.e("P5R-GAME", "Failed to prepare runtime env from intent", t);
        }
    }
}
