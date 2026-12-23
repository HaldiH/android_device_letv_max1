/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * LeEco Le Max (max1) mute switch. The kernel (switch_gpio_letv) reports
 * scancode 600 when the switch is in the silent position, 603 for normal,
 * and exposes the current position in /sys/class/switch/mute_key/state.
 */
package org.lineageos.max1.keyhandler;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioManager;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.util.Log;
import android.view.KeyEvent;

import com.android.internal.os.DeviceKeyHandler;

import java.io.BufferedReader;
import java.io.FileReader;

public class KeyHandler implements DeviceKeyHandler {
    private static final String TAG = "Max1KeyHandler";
    private static final int KEY_SILENT = 600;
    private static final int KEY_NORMAL = 603;
    private static final String STATE_PATH = "/sys/class/switch/mute_key/state";

    private final Context mContext;

    public KeyHandler(Context context) {
        mContext = context;
        IntentFilter f = new IntentFilter(Intent.ACTION_BOOT_COMPLETED);
        f.addAction(Intent.ACTION_LOCKED_BOOT_COMPLETED);
        context.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent intent) {
                syncFromSysfs();
            }
        }, f);
    }

    private void syncFromSysfs() {
        try (BufferedReader r = new BufferedReader(new FileReader(STATE_PATH))) {
            String s = r.readLine();
            if (s != null) {
                apply("1".equals(s.trim()), false);
            }
        } catch (Exception e) {
            Log.w(TAG, "cannot read " + STATE_PATH, e);
        }
    }

    private void apply(boolean silent, boolean feedback) {
        AudioManager am = mContext.getSystemService(AudioManager.class);
        if (am == null) return;
        int mode = silent ? AudioManager.RINGER_MODE_SILENT : AudioManager.RINGER_MODE_NORMAL;
        Log.i(TAG, "mute switch -> " + (silent ? "silent" : "normal"));
        am.setRingerModeInternal(mode);
        if (feedback && !silent) {
            Vibrator v = mContext.getSystemService(Vibrator.class);
            if (v != null && v.hasVibrator()) {
                v.vibrate(VibrationEffect.createOneShot(50, VibrationEffect.DEFAULT_AMPLITUDE));
            }
        }
    }

    @Override
    public KeyEvent handleKeyEvent(KeyEvent event) {
        int sc = event.getScanCode();
        if (sc != KEY_SILENT && sc != KEY_NORMAL) {
            return event;
        }
        if (event.getAction() == KeyEvent.ACTION_UP) {
            apply(sc == KEY_SILENT, true);
        }
        return null;
    }
}
