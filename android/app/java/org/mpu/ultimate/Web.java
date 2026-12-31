package org.mpu.ultimate;

import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.concurrent.ConcurrentHashMap;

/** The game's web requests (android/native/curl_android.cpp calls these). */
public final class Web {
    private static final ConcurrentHashMap<Integer, HttpURLConnection> calls = new ConcurrentHashMap<>();
    private static final ConcurrentHashMap<Integer, InputStream> streams = new ConcurrentHashMap<>();

    static native void setenv(String name, String value);

    static int open(String url, byte[] body, String[] headers, int id, int connect, int quiet, long[] length) {
        try {
            HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
            calls.put(id, c);
            c.setConnectTimeout(connect);
            c.setReadTimeout(quiet);
            c.setUseCaches(false);
            c.setRequestProperty("Accept-Encoding", "identity");
            for (String h : headers) {
                int at = h.indexOf(':');
                if (at > 0) c.setRequestProperty(h.substring(0, at).trim(), h.substring(at + 1).trim());
            }
            if (body != null) {
                c.setDoOutput(true);
                c.setFixedLengthStreamingMode(body.length);
                c.getOutputStream().write(body);
                c.getOutputStream().close();
            }
            int code = c.getResponseCode();
            length[0] = c.getContentLengthLong();
            InputStream in = code >= 400 ? c.getErrorStream() : c.getInputStream();
            if (in != null) streams.put(id, in);
            return code;
        } catch (Exception e) {
            android.util.Log.i("mpu", "[web] " + e);
            return 0;
        }
    }

    /** How many bytes came, -1 at the end, -2 if it broke. */
    static int read(int id, byte[] into) {
        InputStream in = streams.get(id);
        if (in == null) return -1;
        try { return in.read(into); } catch (Exception e) { return -2; }
    }

    static void close(int id) {
        streams.remove(id);
        HttpURLConnection c = calls.remove(id);
        if (c != null) c.disconnect();
    }
}
