package org.mpu.ultimate;

import android.app.Activity;
import android.content.Intent;
import android.content.res.AssetManager;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.BufferedInputStream;
import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** The first screen: the three ROMs, once. After that it goes on to the game. */
public final class Start extends Activity {
    private static final int SIZE = 0x2000000;
    private static final String[] SHA1 = { "1159bd56730094bfc71be30113e1cfc8bacf34f3", "166eda1c05670d337e2c3f15a5db528ae1e5d6e3", "6beb80ff822b96bcf85dcdb512e8b2b7969d8259" };
    private static final String[] NAME = { "Mario Party", "Mario Party 2", "Mario Party 3" };
    private static final int[] COLOR = { 0xFFC8324B, 0xFF2E9E52, 0xFF2F62C9 };
    private final TextView[] state = new TextView[3];
    private TextView line;
    private Button choose, play;
    private boolean busy;

    static File program(Activity a) { return new File(a.getFilesDir(), "program"); }
    static File app(Activity a) { return new File(a.getFilesDir(), "app"); }
    private File rom(int i) { return i == 2 ? new File(app(this), "marioparty3.n64.us.1.0.z64") : new File(program(this), i == 0 ? "marioparty.us.z64" : "marioparty2.us.z64"); }
    private boolean has(int i) { return rom(i).length() == SIZE; }
    private boolean all() { return has(0) && has(1) && has(2); }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        program(this).mkdirs();
        app(this).mkdirs();
        build();
        show("");
        run(() -> { unpack(); return ""; });
    }

    private interface Work { String go() throws Exception; }
    private void run(Work w) {
        busy = true;
        show(null);
        new Thread(() -> {
            String said;
            try { said = w.go(); } catch (Exception e) { android.util.Log.e("mpu", "start", e); said = "That didn't work: " + e.getMessage(); }
            final String s = said;
            runOnUiThread(() -> {
                busy = false;
                show(s);
                if (all() && s.isEmpty() && !isFinishing()) go();
            });
        }).start();
    }
    private void go() {
        Intent i = new Intent(this, Game.class);
        if (getIntent().getExtras() != null) i.putExtras(getIntent().getExtras());
        startActivity(i);
        finish();
    }

    /** The game's own files out of the app, once for each version. */
    private void unpack() throws Exception {
        File mark = new File(program(this), "version.txt");
        String now = String.valueOf(getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime);
        if (mark.exists()) try (BufferedReader r = new BufferedReader(new java.io.FileReader(mark))) { if (now.equals(r.readLine())) return; }
        AssetManager am = getAssets();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(am.open("files.txt")))) {
            for (String f; (f = r.readLine()) != null; ) {
                File to = new File(program(this), f);
                to.getParentFile().mkdirs();
                try (InputStream in = am.open("game/" + f); OutputStream out = new FileOutputStream(to)) { copy(in, out); }
            }
        }
        try (FileOutputStream o = new FileOutputStream(mark)) { o.write(now.getBytes()); }
    }
    private static void copy(InputStream in, OutputStream out) throws Exception {
        byte[] b = new byte[1 << 16];
        for (int n; (n = in.read(b)) > 0; ) out.write(b, 0, n);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        if (result != RESULT_OK || data == null) return;
        List<Uri> files = new ArrayList<>();
        if (data.getClipData() != null) for (int i = 0; i < data.getClipData().getItemCount(); i++) files.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) files.add(data.getData());
        run(() -> {
            String said = "";
            for (Uri u : files) {
                String s = take(u);
                if (!s.isEmpty()) said = s;
            }
            return said;
        });
    }
    private String take(Uri u) throws Exception {
        try (BufferedInputStream in = new BufferedInputStream(getContentResolver().openInputStream(u))) {
            in.mark(4);
            boolean zip = in.read() == 'P' && in.read() == 'K';
            in.reset();
            if (!zip) return keep(read(in));
            String said = "There is no Nintendo 64 ROM in that zip.";
            ZipInputStream z = new ZipInputStream(in);
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                String n = e.getName().toLowerCase(java.util.Locale.ROOT);
                if (n.endsWith(".z64") || n.endsWith(".n64") || n.endsWith(".v64")) said = keep(read(z));
            }
            return said;
        }
    }
    private static byte[] read(InputStream in) throws Exception {
        ByteArrayOutputStream o = new ByteArrayOutputStream(SIZE);
        byte[] b = new byte[1 << 16];
        for (int n; (n = in.read(b)) > 0; ) { o.write(b, 0, n); if (o.size() > SIZE) break; }
        return o.toByteArray();
    }
    private String keep(byte[] d) throws Exception {
        if (d.length != SIZE) return "That isn't one of the three games' ROMs.";
        if (d[0] == 0x37) for (int i = 0; i < SIZE; i += 2) { byte t = d[i]; d[i] = d[i + 1]; d[i + 1] = t; }
        else if (d[0] == 0x40) for (int i = 0; i < SIZE; i += 4) { byte t = d[i]; d[i] = d[i + 3]; d[i + 3] = t; t = d[i + 1]; d[i + 1] = d[i + 2]; d[i + 2] = t; }
        StringBuilder sum = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-1").digest(d)) sum.append(String.format("%02x", b));
        for (int i = 0; i < 3; i++) {
            if (!SHA1[i].contentEquals(sum)) continue;
            File to = rom(i), tmp = new File(to.getPath() + ".new");
            try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(d); }
            return tmp.renameTo(to) ? "" : "There is no room for it on this phone.";
        }
        return "One of those isn't an unchanged USA version of Mario Party 1, 2 or 3.";
    }

    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private static GradientDrawable box(int color, int radius) { GradientDrawable g = new GradientDrawable(); g.setColor(color); g.setCornerRadius(radius); return g; }
    private TextView text(String s, float size) { TextView t = new TextView(this); t.setText(s); t.setTextSize(size); t.setTextColor(Color.WHITE); t.setGravity(Gravity.CENTER); return t; }
    private void build() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setGravity(Gravity.CENTER);
        root.setPadding(dp(24), dp(12), dp(24), dp(12));
        root.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[] { 0xFF5A50D8, 0xFF351A78 }));
        TextView title = text("Mario Party Ultimate", 28);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        root.addView(title);
        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.CENTER);
        for (int i = 0; i < 3; i++) {
            LinearLayout card = new LinearLayout(this);
            card.setOrientation(LinearLayout.VERTICAL);
            card.setPadding(dp(16), dp(12), dp(16), dp(12));
            card.setBackground(box(COLOR[i], dp(12)));
            card.addView(text(NAME[i], 17));
            card.addView(state[i] = text("", 14));
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(dp(170), LinearLayout.LayoutParams.WRAP_CONTENT);
            p.setMargins(dp(6), dp(14), dp(6), dp(14));
            row.addView(card, p);
        }
        root.addView(row);
        root.addView(line = text("", 15));
        LinearLayout buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.CENTER);
        choose = new Button(this);
        choose.setText("Choose ROMs");
        choose.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("*/*");
            i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            startActivityForResult(i, 1);
        });
        play = new Button(this);
        play.setText("Play");
        play.setOnClickListener(v -> go());
        buttons.addView(choose);
        buttons.addView(play);
        root.addView(buttons);
        setContentView(root);
    }
    private void show(String said) {
        for (int i = 0; i < 3; i++) state[i].setText(has(i) ? "Ready" : "Needed");
        line.setText(busy ? "One moment..." : said != null && !said.isEmpty() ? said : all() ? "" : "Choose your own USA ROMs of all three games. You can pick them together, zipped or not.");
        choose.setEnabled(!busy);
        play.setVisibility(all() ? View.VISIBLE : View.GONE);
        play.setEnabled(!busy);
    }
}
