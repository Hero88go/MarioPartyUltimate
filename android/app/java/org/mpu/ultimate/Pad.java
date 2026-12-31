package org.mpu.ultimate;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;

/** The Nintendo 64 controller on the screen. The places and the look are Vanilla Deluxe's on a phone; a touch beside the buttons is the menus'. */
public final class Pad extends View {
    static native void set(int buttons, int lx, int ly, int rx, int ry, int lt, int rt);

    // SDL's controller buttons.
    private static final int A = 1, X = 1 << 2, BACK = 1 << 4, START = 1 << 6, L = 1 << 9;
    private static final int Z = 1 << 24, R = 1 << 25, CU = 1 << 26, CD = 1 << 27, CL = 1 << 28, CR = 1 << 29;
    private static final int MENU = BACK;

    private static final class Key {
        final int bit; final String name; final float size; final int color; float x, y;
        Key(int bit, String name, float size, int color) { this.bit = bit; this.name = name; this.size = size; this.color = color; }
    }
    private static final int WHITE = Color.argb(217, 255, 255, 255), INK = Color.argb(115, 0, 0, 0);
    private static final int GOLD = Color.argb(235, 255, 206, 60), BLUE = Color.argb(235, 110, 170, 255), GREEN = Color.argb(235, 120, 230, 140);
    private final Key a = new Key(A, "A", 1.03f, BLUE), b = new Key(X, "B", 1.03f, GREEN), z = new Key(Z, "Z", .69f, WHITE);
    private final Key l = new Key(L, "L", .69f, WHITE), r = new Key(R, "R", .69f, WHITE), start = new Key(START, "START", .62f, WHITE);
    private final Key cu = new Key(CU, "\u25B2", .56f, GOLD), cd = new Key(CD, "\u25BC", .56f, GOLD), cl = new Key(CL, "\u25C0", .56f, GOLD), cr = new Key(CR, "\u25B6", .56f, GOLD);
    private final Key menu = new Key(MENU, "", .72f, WHITE);
    private final Key[] keys = { a, b, z, l, r, start, cu, cd, cl, cr, menu };
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private float radius, stickX, stickY, knobX, knobY;
    private int stickFinger = -1, held;
    private final int[] finger = new int[32];  // what each touch began on: 0 nothing here, 1 the stick, 2 the buttons
    private boolean hidden;

    Pad(Context context) { super(context); }

    @Override protected void onSizeChanged(int w0, int h0, int ow, int oh) { place(); }
    @Override public WindowInsets onApplyWindowInsets(WindowInsets insets) { post(this::place); return super.onApplyWindowInsets(insets); }

    private void place() {
        float left = 0, top = 0, w = getWidth(), h = getHeight();
        WindowInsets in = getRootWindowInsets();
        DisplayCutout cut = in == null ? null : in.getDisplayCutout();
        if (cut != null) { left = cut.getSafeInsetLeft(); top = cut.getSafeInsetTop(); w -= left + cut.getSafeInsetRight(); h -= top + cut.getSafeInsetBottom(); }
        float side = Math.min(w, h), margin = side * .028f;
        radius = side * .078f;
        stickX = left + margin + radius * 2.1f; stickY = top + h - radius * 2.5f;
        put(a, left + w - margin - radius * 1.12f, top + h - radius * 2.66f);
        put(b, a.x - 1.87f * radius, a.y + .94f * radius);
        put(z, a.x - 1.8f * radius, a.y - 1.15f * radius);
        float cx = a.x - .3f * radius, cy = a.y - 3.5f * radius;
        put(cu, cx, cy - 1.0f * radius); put(cd, cx, cy + 1.0f * radius); put(cl, cx - 1.0f * radius, cy); put(cr, cx + 1.0f * radius, cy);
        put(start, left + w * .5f, top + h - radius * .82f);
        put(l, left + margin + radius * .8f, top + radius * 1.2f);
        put(r, left + w - margin - radius * 2.85f, top + radius * 1.2f);
        put(menu, left + w - margin - radius * .72f, top + margin + radius * .72f);
        invalidate();
    }
    private static void put(Key k, float x, float y) { k.x = x; k.y = y; }

    private int hit(float x, float y) {
        int bits = 0;
        for (Key k : keys) if (Math.hypot(x - k.x, y - k.y) < radius * (k.size + .12f)) bits |= k.bit;
        return bits;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int action = e.getActionMasked(), at = e.getActionIndex(), id = e.getPointerId(at);
        if (hidden) {  // (a controller was used last: a touch brings the buttons back)
            hidden = false;
            invalidate();
        }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            float x = e.getX(at), y = e.getY(at);
            int what = hit(x, y) != 0 ? 2 : Math.hypot(x - stickX, y - stickY) < radius * 2.6f && stickFinger < 0 ? 1 : 0;
            if (id < finger.length) finger[id] = what;
            if (what == 1) stickFinger = id;
            if (what == 0 && action == MotionEvent.ACTION_DOWN) return false;  // the menus'
        } else if (action == MotionEvent.ACTION_CANCEL || action == MotionEvent.ACTION_UP) {
            stickFinger = -1;
            java.util.Arrays.fill(finger, 0);
            send(0, 0, 0);
            return true;
        } else if (action == MotionEvent.ACTION_POINTER_UP) {
            if (id == stickFinger) stickFinger = -1;
            if (id < finger.length) finger[id] = 0;
        }
        int bits = 0;
        float x = 0, y = 0;
        for (int i = 0; i < e.getPointerCount(); i++) {
            int p = e.getPointerId(i);
            if (p >= finger.length) continue;
            if (p == stickFinger) {
                x = (e.getX(i) - stickX) / (radius * 1.5f); y = (e.getY(i) - stickY) / (radius * 1.5f);
                float far = (float) Math.hypot(x, y);
                if (far > 1) { x /= far; y /= far; }
            } else if (finger[p] == 2 && !(action == MotionEvent.ACTION_POINTER_UP && i == at)) bits |= hit(e.getX(i), e.getY(i));
        }
        send(bits, x, y);
        return true;
    }

    private void send(int bits, float x, float y) {
        final int full = 32767;
        set(bits & 0xFFFFFF, (int) (x * full), (int) (y * full), (bits & CR) != 0 ? full : (bits & CL) != 0 ? -full : 0,
            (bits & CD) != 0 ? full : (bits & CU) != 0 ? -full : 0, (bits & Z) != 0 ? full : 0, (bits & R) != 0 ? full : 0);
        if ((bits & ~held) != 0) performHapticFeedback(android.view.HapticFeedbackConstants.VIRTUAL_KEY);
        held = bits; knobX = x; knobY = y;
        invalidate();
    }

    void controllerUsed() { if (!hidden) { hidden = true; postInvalidate(); } }
    static boolean isController(int source) { return (source & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (source & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK; }

    @Override protected void onDraw(Canvas c) {
        if (hidden || radius == 0) return;
        circle(c, stickX, stickY, radius * 1.9f, INK, 0);
        circle(c, stickX, stickY, radius * 1.9f, WHITE, 1);
        circle(c, stickX + knobX * radius * 1.1f, stickY + knobY * radius * 1.1f, radius * .85f, stickFinger >= 0 ? WHITE : Color.argb(120, 255, 255, 255), 0);
        for (Key k : keys) {
            boolean on = (held & k.bit) != 0;
            circle(c, k.x, k.y, radius * k.size, INK, 0);
            circle(c, k.x, k.y, radius * k.size, k.color, on ? 3 : 1);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(k.color);
            if (k == menu) {
                for (int s = -1; s <= 1; s += 2) c.drawRect(k.x + s * radius * .2f - radius * .09f, k.y - radius * .29f, k.x + s * radius * .2f + radius * .09f, k.y + radius * .29f, paint);
                continue;
            }
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTypeface(Typeface.DEFAULT_BOLD);
            paint.setTextSize(radius * k.size * (k.name.length() > 2 ? .5f : 1f));
            c.drawText(k.name, k.x, k.y - (paint.ascent() + paint.descent()) / 2, paint);
        }
    }
    private void circle(Canvas c, float x, float y, float r, int color, float line) {
        paint.setStyle(line > 0 ? Paint.Style.STROKE : Paint.Style.FILL);
        paint.setStrokeWidth(line * radius * .05f);
        paint.setColor(color);
        c.drawCircle(x, y, r, paint);
    }
}
