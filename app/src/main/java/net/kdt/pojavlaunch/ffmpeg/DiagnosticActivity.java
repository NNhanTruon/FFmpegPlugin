package net.kdt.pojavlaunch.ffmpeg;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.os.Bundle;
import android.widget.Button;
import android.widget.TextView;
import android.widget.Toast;

public class DiagnosticActivity extends Activity {
    private TextView reportView;
    private Button rerunBtn;
    private Button copyBtn;
    private volatile String latestReport = "";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_diagnostic);

        reportView = findViewById(R.id.tv_report);
        rerunBtn = findViewById(R.id.btn_rerun);
        copyBtn = findViewById(R.id.btn_copy);

        rerunBtn.setOnClickListener(v -> runDiagnostics());
        copyBtn.setOnClickListener(v -> {
            ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
            if (cm != null) {
                cm.setPrimaryClip(ClipData.newPlainText("FFmpegPluginReport", latestReport));
                Toast.makeText(this, "Diagnostic report copied", Toast.LENGTH_SHORT).show();
            }
        });

        runDiagnostics();
    }

    private void runDiagnostics() {
        rerunBtn.setEnabled(false);
        reportView.setText("Running FFmpeg, MediaCodec, and OpenGL ES GPU diagnostics...");
        new Thread(() -> {
            String report = FFmpegBridge.buildFullDiagnosticReport(getApplicationContext());
            latestReport = report;
            runOnUiThread(() -> {
                reportView.setText(report);
                rerunBtn.setEnabled(true);
            });
        }, "ffmpeg-diag").start();
    }
}
