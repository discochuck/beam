package org.omarchy.beam;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.MulticastSocket;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class MainActivity extends Activity {
    private static final String MULTICAST_ADDR = "224.0.0.167";
    private static final int PORT = 53317;
    private static final int REQ_PICK_FILE = 1001;

    private static final int BG = Color.parseColor("#0b0b0e");
    private static final int SURFACE = Color.parseColor("#131318");
    private static final int BORDER = Color.parseColor("#25252f");
    private static final int ACCENT = Color.parseColor("#FFD60A");
    private static final int FG = Color.parseColor("#f2f4fb");
    private static final int MUTED = Color.parseColor("#7f849c");
    private static final int GREEN = Color.parseColor("#a6e3a1");

    private final String selfAlias = Build.MODEL != null ? Build.MODEL : "Android";
    private final String fingerprint = UUID.randomUUID().toString().replace("-", "").toUpperCase();
    private final Map<String, Peer> peers = new LinkedHashMap<>();
    private final Map<String, String> uploadTokens = new ConcurrentHashMap<>();
    private final Map<String, String> uploadNames = new ConcurrentHashMap<>();
    private String activeSessionId = "";

    private final ExecutorService io = Executors.newCachedThreadPool();
    private volatile boolean running = true;
    private ServerSocket httpServer;
    private MulticastSocket multicastSocket;
    private WifiManager.MulticastLock multicastLock;

    private String selectedPeerKey = "";
    private Uri pendingShareUri = null;
    private String pendingShareText = null;

    private LinearLayout peerListBox;
    private TextView statusView;
    private TextView incomingView;
    private EditText manualIpInput;

    static class Peer {
        String id, alias, ip, transport;
        int port;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        buildUi();
        handleIncomingIntent(getIntent());
        startNetwork();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        handleIncomingIntent(intent);
    }

    @Override
    protected void onDestroy() {
        running = false;
        try { if (httpServer != null) httpServer.close(); } catch (Exception ignored) {}
        try { if (multicastSocket != null) multicastSocket.close(); } catch (Exception ignored) {}
        try { if (multicastLock != null && multicastLock.isHeld()) multicastLock.release(); } catch (Exception ignored) {}
        io.shutdownNow();
        super.onDestroy();
    }

    private void handleIncomingIntent(Intent intent) {
        if (intent == null || !Intent.ACTION_SEND.equals(intent.getAction())) return;
        String text = intent.getStringExtra(Intent.EXTRA_TEXT);
        Uri uri = intent.getParcelableExtra(Intent.EXTRA_STREAM);
        if (uri != null) {
            pendingShareUri = uri;
            setStatus("Ready to beam shared file — tap a peer or Send File");
        } else if (text != null && !text.isEmpty()) {
            pendingShareText = text;
            setStatus("Ready to beam shared text — tap Send Clipboard");
        }
    }

    private void buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(BG);
        int pad = dp(16);
        root.setPadding(pad, dp(42), pad, pad);

        // Header
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(dp(14), dp(12), dp(14), dp(12));
        header.setBackground(boxBg(SURFACE, BORDER, dp(6)));

        TextView brand = new TextView(this);
        brand.setText("BEAM");
        brand.setTextColor(ACCENT);
        brand.setTextSize(16);
        brand.setTypeface(Typeface.DEFAULT_BOLD);
        header.addView(brand);

        TextView self = new TextView(this);
        self.setText("  ● " + selfAlias + " :53317");
        self.setTextColor(MUTED);
        self.setTextSize(12);
        LinearLayout.LayoutParams lpSelf = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        self.setLayoutParams(lpSelf);
        header.addView(self);

        Button scanBtn = makeBtn("Scan", false);
        scanBtn.setOnClickListener(v -> io.execute(this::sendAnnounce));
        header.addView(scanBtn);
        root.addView(header);

        // Status line
        statusView = new TextView(this);
        statusView.setText("Listening on LAN :53317 (LocalSend v2) · Add Tailnet IP below");
        statusView.setTextColor(MUTED);
        statusView.setTextSize(12);
        statusView.setPadding(dp(2), dp(12), dp(2), dp(8));
        root.addView(statusView);

        // Manual / Tailnet peer row
        LinearLayout addRow = new LinearLayout(this);
        addRow.setOrientation(LinearLayout.HORIZONTAL);
        addRow.setGravity(Gravity.CENTER_VERTICAL);

        manualIpInput = new EditText(this);
        manualIpInput.setHint("Tailnet / LAN IP (e.g. 100.112.177.39)");
        manualIpInput.setHintTextColor(MUTED);
        manualIpInput.setTextColor(FG);
        manualIpInput.setTextSize(13);
        manualIpInput.setSingleLine(true);
        manualIpInput.setBackground(boxBg(SURFACE, BORDER, dp(4)));
        manualIpInput.setPadding(dp(10), dp(8), dp(10), dp(8));
        addRow.addView(manualIpInput, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        Button addBtn = makeBtn("Add", false);
        LinearLayout.LayoutParams addLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        addLp.leftMargin = dp(8);
        addBtn.setLayoutParams(addLp);
        addBtn.setOnClickListener(v -> {
            String ip = manualIpInput.getText().toString().trim();
            if (!ip.isEmpty()) {
                Peer p = new Peer();
                p.id = "manual:" + ip;
                p.alias = ip.startsWith("100.") ? "Tailnet (" + ip + ")" : ip;
                p.ip = ip;
                p.port = PORT;
                p.transport = ip.startsWith("100.") ? "Tailnet" : "LAN";
                upsertPeer(p);
                manualIpInput.setText("");
            }
        });
        addRow.addView(addBtn);
        root.addView(addRow);

        // Peers scroll box
        ScrollView scroll = new ScrollView(this);
        LinearLayout.LayoutParams scrollLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
        scrollLp.topMargin = dp(12);
        scrollLp.bottomMargin = dp(12);
        scroll.setLayoutParams(scrollLp);
        scroll.setBackground(boxBg(Color.parseColor("#111116"), BORDER, dp(6)));

        peerListBox = new LinearLayout(this);
        peerListBox.setOrientation(LinearLayout.VERTICAL);
        peerListBox.setPadding(dp(8), dp(8), dp(8), dp(8));
        scroll.addView(peerListBox);
        root.addView(scroll);

        // Incoming card
        incomingView = new TextView(this);
        incomingView.setVisibility(View.GONE);
        incomingView.setTextColor(FG);
        incomingView.setTextSize(13);
        incomingView.setPadding(dp(12), dp(10), dp(12), dp(10));
        incomingView.setBackground(boxBg(Color.parseColor("#16161e"), ACCENT, dp(6)));
        LinearLayout.LayoutParams incLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        incLp.bottomMargin = dp(10);
        incomingView.setLayoutParams(incLp);
        root.addView(incomingView);

        // Bottom actions
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        Button sendFileBtn = makeBtn("Send File", true);
        sendFileBtn.setOnClickListener(v -> {
            if (pendingShareUri != null) {
                Uri u = pendingShareUri;
                pendingShareUri = null;
                sendUriToSelected(u);
            } else {
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                i.addCategory(Intent.CATEGORY_OPENABLE);
                i.setType("*/*");
                startActivityForResult(i, REQ_PICK_FILE);
            }
        });
        actions.addView(sendFileBtn, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        Button sendClipBtn = makeBtn("Send Clipboard", false);
        LinearLayout.LayoutParams clipLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        clipLp.leftMargin = dp(10);
        sendClipBtn.setLayoutParams(clipLp);
        sendClipBtn.setOnClickListener(v -> sendClipboardToSelected());
        actions.addView(sendClipBtn);
        root.addView(actions);

        setContentView(root);
        renderPeers();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_PICK_FILE && resultCode == RESULT_OK && data != null && data.getData() != null) {
            sendUriToSelected(data.getData());
        }
    }

    private void startNetwork() {
        io.execute(this::runHttpServer);
        io.execute(this::runMulticastListener);
        io.execute(() -> {
            try { Thread.sleep(400); } catch (InterruptedException ignored) {}
            sendAnnounce();
        });
    }

    private void runMulticastListener() {
        try {
            WifiManager wm = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (wm != null) {
                multicastLock = wm.createMulticastLock("beam-multicast");
                multicastLock.setReferenceCounted(true);
                multicastLock.acquire();
            }
            multicastSocket = new MulticastSocket(PORT);
            multicastSocket.setReuseAddress(true);
            multicastSocket.joinGroup(InetAddress.getByName(MULTICAST_ADDR));
            byte[] buf = new byte[4096];
            while (running) {
                DatagramPacket pkt = new DatagramPacket(buf, buf.length);
                multicastSocket.receive(pkt);
                String jsonStr = new String(pkt.getData(), 0, pkt.getLength(), StandardCharsets.UTF_8);
                JSONObject obj = new JSONObject(jsonStr);
                String fp = obj.optString("fingerprint", "");
                if (fp.isEmpty() || fp.equals(fingerprint)) continue;
                Peer p = new Peer();
                p.id = fp;
                p.alias = obj.optString("alias", pkt.getAddress().getHostAddress());
                p.ip = pkt.getAddress().getHostAddress();
                p.port = obj.optInt("port", PORT);
                p.transport = "LAN";
                upsertPeer(p);
            }
        } catch (Exception ignored) {}
    }

    private void sendAnnounce() {
        try {
            JSONObject obj = localInfo(true);
            byte[] data = obj.toString().getBytes(StandardCharsets.UTF_8);
            DatagramPacket pkt = new DatagramPacket(data, data.length, InetAddress.getByName(MULTICAST_ADDR), PORT);
            if (multicastSocket != null) multicastSocket.send(pkt);
            setStatus("Scanned LAN for LocalSend / Beam peers");
        } catch (Exception e) {
            setStatus("Scan error: " + e.getMessage());
        }
    }

    private JSONObject localInfo(boolean announce) throws Exception {
        JSONObject o = new JSONObject();
        o.put("alias", selfAlias);
        o.put("version", "2.0");
        o.put("deviceModel", "Android");
        o.put("deviceType", "mobile");
        o.put("fingerprint", fingerprint);
        o.put("port", PORT);
        o.put("protocol", "http");
        o.put("download", false);
        if (announce) o.put("announcement", true);
        return o;
    }

    private void runHttpServer() {
        try {
            httpServer = new ServerSocket(PORT);
            while (running) {
                Socket sock = httpServer.accept();
                io.execute(() -> handleHttp(sock));
            }
        } catch (Exception e) {
            setStatus("Listener error: " + e.getMessage());
        }
    }

    private void handleHttp(Socket sock) {
        try (Socket s = sock) {
            BufferedInputStream in = new BufferedInputStream(s.getInputStream());
            OutputStream out = s.getOutputStream();

            ByteArrayOutputStream headBuf = new ByteArrayOutputStream();
            int prev = -1, curr;
            int crlfCount = 0;
            while ((curr = in.read()) != -1) {
                headBuf.write(curr);
                if (headBuf.size() >= 4) {
                    byte[] arr = headBuf.toByteArray();
                    int n = arr.length;
                    if (arr[n-4] == '\r' && arr[n-3] == '\n' && arr[n-2] == '\r' && arr[n-1] == '\n') break;
                }
            }
            String headerText = headBuf.toString(StandardCharsets.UTF_8.name());
            String[] lines = headerText.split("\r\n");
            if (lines.length == 0) return;
            String[] reqParts = lines[0].split(" ");
            String method = reqParts.length > 0 ? reqParts[0] : "GET";
            String fullPath = reqParts.length > 1 ? reqParts[1] : "/";
            String path = fullPath.contains("?") ? fullPath.substring(0, fullPath.indexOf('?')) : fullPath;
            String query = fullPath.contains("?") ? fullPath.substring(fullPath.indexOf('?') + 1) : "";

            long contentLength = 0;
            for (int i = 1; i < lines.length; i++) {
                if (lines[i].toLowerCase().startsWith("content-length:")) {
                    contentLength = Long.parseLong(lines[i].substring(15).trim());
                }
            }

            if (path.equals("/api/localsend/v2/info") || path.equals("/api/localsend/v2/register")) {
                if (contentLength > 0) readExact(in, contentLength);
                writeHttp(out, 200, "OK", "application/json", localInfo(false).toString().getBytes(StandardCharsets.UTF_8));
                return;
            }

            if (method.equals("POST") && path.equals("/api/localsend/v2/prepare-upload")) {
                byte[] body = readExact(in, contentLength);
                JSONObject req = new JSONObject(new String(body, StandardCharsets.UTF_8));
                JSONObject files = req.getJSONObject("files");
                JSONObject info = req.optJSONObject("info");
                String sender = info != null ? info.optString("alias", "Peer") : "Peer";

                activeSessionId = UUID.randomUUID().toString();
                uploadTokens.clear();
                uploadNames.clear();

                JSONObject respFiles = new JSONObject();
                StringBuilder inlineText = new StringBuilder();
                boolean allText = files.length() > 0;

                java.util.Iterator<String> keys = files.keys();
                while (keys.hasNext()) {
                    String fid = keys.next();
                    JSONObject fo = files.getJSONObject(fid);
                    String ft = fo.optString("fileType", "");
                    String prevTxt = fo.optString("preview", "");
                    if ("text/plain".equals(ft) && !prevTxt.isEmpty()) {
                        if (inlineText.length() > 0) inlineText.append("\n");
                        inlineText.append(prevTxt);
                    } else {
                        allText = false;
                        String tok = UUID.randomUUID().toString();
                        uploadTokens.put(fid, tok);
                        uploadNames.put(fid, fo.optString("fileName", "beam-file"));
                        respFiles.put(fid, tok);
                    }
                }

                if (allText) {
                    String txt = inlineText.toString();
                    writeHttp(out, 204, "No Content", "text/plain", new byte[0]);
                    runOnUiThread(() -> {
                        ClipboardManager cm = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
                        if (cm != null) cm.setPrimaryClip(ClipData.newPlainText("Beam", txt));
                        incomingView.setVisibility(View.VISIBLE);
                        incomingView.setText("Copied from " + sender + ":\n" + txt);
                        if (txt.startsWith("http://") || txt.startsWith("https://")) {
                            incomingView.setOnClickListener(v -> startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(txt))));
                        }
                    });
                    return;
                }

                JSONObject resp = new JSONObject();
                resp.put("sessionId", activeSessionId);
                resp.put("files", respFiles);
                writeHttp(out, 200, "OK", "application/json", resp.toString().getBytes(StandardCharsets.UTF_8));
                return;
            }

            if (method.equals("POST") && path.equals("/api/localsend/v2/upload")) {
                String fid = queryParam(query, "fileId");
                String fname = uploadNames.getOrDefault(fid, "beam-file");
                ContentValues cv = new ContentValues();
                cv.put(MediaStore.Downloads.DISPLAY_NAME, fname);
                cv.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/Beam");
                Uri uri = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv);
                if (uri != null) {
                    try (OutputStream fos = getContentResolver().openOutputStream(uri)) {
                        byte[] buf = new byte[65536];
                        long rem = contentLength;
                        while (rem > 0) {
                            int r = in.read(buf, 0, (int) Math.min(buf.length, rem));
                            if (r <= 0) break;
                            fos.write(buf, 0, r);
                            rem -= r;
                        }
                    }
                }
                writeHttp(out, 200, "OK", "text/plain", new byte[0]);
                runOnUiThread(() -> {
                    incomingView.setVisibility(View.VISIBLE);
                    incomingView.setText("Saved to Downloads/Beam/" + fname);
                });
                return;
            }

            writeHttp(out, 404, "Not Found", "text/plain", "Not Found".getBytes(StandardCharsets.UTF_8));
        } catch (Exception ignored) {}
    }

    private void sendClipboardToSelected() {
        Peer peer = selectedPeer();
        if (peer == null) { toast("Select or add a peer first"); return; }
        String text = pendingShareText;
        pendingShareText = null;
        if (TextUtils.isEmpty(text)) {
            ClipboardManager cm = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
            if (cm != null && cm.hasPrimaryClip() && cm.getPrimaryClip().getItemCount() > 0) {
                CharSequence cs = cm.getPrimaryClip().getItemAt(0).coerceToText(this);
                if (cs != null) text = cs.toString().trim();
            }
        }
        if (TextUtils.isEmpty(text)) { toast("Clipboard is empty"); return; }
        final String payloadText = text;
        io.execute(() -> {
            try {
                JSONObject f = new JSONObject();
                f.put("id", "t1");
                f.put("fileName", "message.txt");
                f.put("size", payloadText.getBytes(StandardCharsets.UTF_8).length);
                f.put("fileType", "text/plain");
                f.put("preview", payloadText);
                JSONObject files = new JSONObject().put("t1", f);
                JSONObject body = new JSONObject().put("info", localInfo(false)).put("files", files);

                HttpURLConnection c = (HttpURLConnection) new URL("http://" + peer.ip + ":" + peer.port + "/api/localsend/v2/prepare-upload").openConnection();
                c.setRequestMethod("POST");
                c.setRequestProperty("Content-Type", "application/json");
                c.setDoOutput(true);
                c.getOutputStream().write(body.toString().getBytes(StandardCharsets.UTF_8));
                int code = c.getResponseCode();
                c.disconnect();
                setStatus(code == 204 || code == 200 ? "Beamed clipboard to " + peer.alias : "Send failed (HTTP " + code + ")");
            } catch (Exception e) {
                setStatus("Send error: " + e.getMessage());
            }
        });
    }

    private void sendUriToSelected(Uri uri) {
        Peer peer = selectedPeer();
        if (peer == null) { toast("Select or add a peer first"); return; }
        io.execute(() -> {
            try {
                String name = "beam-file";
                long size = 0;
                try (Cursor c = getContentResolver().query(uri, null, null, null, null)) {
                    if (c != null && c.moveToFirst()) {
                        int ni = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                        int si = c.getColumnIndex(OpenableColumns.SIZE);
                        if (ni >= 0) name = c.getString(ni);
                        if (si >= 0) size = c.getLong(si);
                    }
                }
                JSONObject f = new JSONObject();
                f.put("id", "f1");
                f.put("fileName", name);
                f.put("size", size);
                f.put("fileType", "application/octet-stream");
                JSONObject body = new JSONObject().put("info", localInfo(false)).put("files", new JSONObject().put("f1", f));

                HttpURLConnection prep = (HttpURLConnection) new URL("http://" + peer.ip + ":" + peer.port + "/api/localsend/v2/prepare-upload").openConnection();
                prep.setRequestMethod("POST");
                prep.setRequestProperty("Content-Type", "application/json");
                prep.setDoOutput(true);
                prep.getOutputStream().write(body.toString().getBytes(StandardCharsets.UTF_8));
                if (prep.getResponseCode() != 200) {
                    setStatus("Peer declined or error (" + prep.getResponseCode() + ")");
                    return;
                }
                JSONObject resp = new JSONObject(new String(prep.getInputStream().readAllBytes(), StandardCharsets.UTF_8));
                String sid = resp.getString("sessionId");
                String tok = resp.getJSONObject("files").getString("f1");
                prep.disconnect();

                String upUrl = "http://" + peer.ip + ":" + peer.port + "/api/localsend/v2/upload?sessionId="
                        + URLEncoder.encode(sid, "UTF-8") + "&fileId=f1&token=" + URLEncoder.encode(tok, "UTF-8");
                HttpURLConnection up = (HttpURLConnection) new URL(upUrl).openConnection();
                up.setRequestMethod("POST");
                up.setRequestProperty("Content-Type", "application/octet-stream");
                up.setDoOutput(true);
                try (InputStream is = getContentResolver().openInputStream(uri); OutputStream os = up.getOutputStream()) {
                    byte[] buf = new byte[65536];
                    int r;
                    while ((r = is.read(buf)) > 0) os.write(buf, 0, r);
                }
                int code = up.getResponseCode();
                up.disconnect();
                setStatus(code == 200 ? "Beamed " + name + " to " + peer.alias : "Upload failed (" + code + ")");
            } catch (Exception e) {
                setStatus("Send error: " + e.getMessage());
            }
        });
    }

    private void upsertPeer(Peer p) {
        synchronized (peers) {
            peers.put(p.id, p);
            if (selectedPeerKey.isEmpty()) selectedPeerKey = p.id;
        }
        runOnUiThread(this::renderPeers);
    }

    private Peer selectedPeer() {
        synchronized (peers) {
            return peers.get(selectedPeerKey);
        }
    }

    private void renderPeers() {
        peerListBox.removeAllViews();
        synchronized (peers) {
            if (peers.isEmpty()) {
                TextView empty = new TextView(this);
                empty.setText("No peers yet — tap Scan or enter Tailnet IP");
                empty.setTextColor(MUTED);
                empty.setPadding(dp(12), dp(24), dp(12), dp(24));
                empty.setGravity(Gravity.CENTER);
                peerListBox.addView(empty);
                return;
            }
            for (Peer p : peers.values()) {
                boolean sel = p.id.equals(selectedPeerKey);
                LinearLayout row = new LinearLayout(this);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setPadding(dp(12), dp(12), dp(12), dp(12));
                row.setBackground(boxBg(sel ? Color.parseColor("#1c1c25") : Color.TRANSPARENT, sel ? ACCENT : BORDER, dp(4)));
                LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                rlp.bottomMargin = dp(6);
                row.setLayoutParams(rlp);

                TextView tv = new TextView(this);
                tv.setText(p.alias + "\n" + p.transport + " · " + p.ip);
                tv.setTextColor(sel ? FG : Color.parseColor("#cdd6f4"));
                tv.setTextSize(13);
                row.addView(tv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

                TextView badge = new TextView(this);
                badge.setText(p.transport);
                badge.setTextColor(p.transport.equals("LAN") ? GREEN : Color.parseColor("#89b4fa"));
                badge.setTextSize(11);
                row.addView(badge);

                row.setOnClickListener(v -> {
                    selectedPeerKey = p.id;
                    renderPeers();
                });
                peerListBox.addView(row);
            }
        }
    }

    private Button makeBtn(String text, boolean primary) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(13);
        b.setTextColor(primary ? BG : FG);
        b.setTypeface(primary ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        b.setBackground(boxBg(primary ? ACCENT : SURFACE, primary ? ACCENT : BORDER, dp(4)));
        b.setPadding(dp(14), dp(8), dp(14), dp(8));
        return b;
    }

    private GradientDrawable boxBg(int fill, int stroke, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setStroke(dp(1), stroke);
        d.setCornerRadius(radius);
        return d;
    }

    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private void setStatus(String s) { runOnUiThread(() -> statusView.setText(s)); }
    private void toast(String s) { runOnUiThread(() -> Toast.makeText(this, s, Toast.LENGTH_SHORT).show()); }

    private static byte[] readExact(InputStream in, long len) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        long rem = len;
        while (rem > 0) {
            int r = in.read(buf, 0, (int) Math.min(buf.length, rem));
            if (r <= 0) break;
            out.write(buf, 0, r);
            rem -= r;
        }
        return out.toByteArray();
    }

    private static void writeHttp(OutputStream out, int code, String text, String ct, byte[] body) throws Exception {
        String h = "HTTP/1.1 " + code + " " + text + "\r\nContent-Type: " + ct
                + "\r\nContent-Length: " + body.length + "\r\nConnection: close\r\n\r\n";
        out.write(h.getBytes(StandardCharsets.UTF_8));
        out.write(body);
        out.flush();
    }

    private static String queryParam(String q, String key) {
        for (String p : q.split("&")) {
            int eq = p.indexOf('=');
            if (eq > 0 && p.substring(0, eq).equals(key)) return p.substring(eq + 1);
        }
        return "";
    }
}
