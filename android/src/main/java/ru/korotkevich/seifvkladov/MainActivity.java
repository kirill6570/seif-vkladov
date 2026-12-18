package ru.korotkevich.seifvkladov;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.net.http.SslError;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.webkit.CookieManager;
import android.webkit.SslErrorHandler;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.ByteArrayInputStream;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;

public final class MainActivity extends Activity {
    private static final String HOST = "157.22.206.116";
    private static final String HOME = "https://" + HOST + "/";
    private static final int HEADER_COLOR = Color.rgb(23, 61, 54);

    private WebView web;
    private LinearLayout notice;
    private TextView message;

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().setStatusBarColor(HEADER_COLOR);
        getWindow().setNavigationBarColor(HEADER_COLOR);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.addView(createHeader());
        notice = createNotice();
        root.addView(notice, new LinearLayout.LayoutParams(MATCH_PARENT, 0, 1));
        web = createWebView();
        root.addView(web, new LinearLayout.LayoutParams(MATCH_PARENT, 0, 1));
        setContentView(root);
        loadHome();
    }

    private int dp(int value) {
        return Math.round(getResources().getDisplayMetrics().density * value);
    }

    private LinearLayout createHeader() {
        LinearLayout bar = new LinearLayout(this);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setPadding(dp(14), 0, dp(6), 0);
        bar.setBackgroundColor(HEADER_COLOR);

        TextView title = new TextView(this);
        title.setText("Сейф вкладов");
        title.setTextColor(Color.WHITE);
        title.setTextSize(18);
        title.setGravity(Gravity.CENTER_VERTICAL);
        bar.addView(title, new LinearLayout.LayoutParams(0, dp(52), 1));

        Button browser = new Button(this);
        browser.setAllCaps(false);
        browser.setText("В браузере");
        browser.setOnClickListener(v -> openBrowser());
        bar.addView(browser);
        return bar;
    }

    private LinearLayout createNotice() {
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER);
        panel.setPadding(dp(24), dp(18), dp(24), dp(18));
        message = new TextView(this);
        message.setTextSize(17);
        message.setGravity(Gravity.CENTER);
        panel.addView(message);

        Button retry = new Button(this);
        retry.setAllCaps(false);
        retry.setText("Повторить");
        retry.setOnClickListener(v -> loadHome());
        panel.addView(retry);
        panel.setVisibility(View.GONE);
        return panel;
    }

    private WebView createWebView() {
        WebView view = new WebView(this);
        WebSettings settings = view.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        settings.setSupportMultipleWindows(false);
        settings.setJavaScriptCanOpenWindowsAutomatically(false);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            settings.setSafeBrowsingEnabled(true);
        }
        CookieManager.getInstance().setAcceptThirdPartyCookies(view, false);
        view.setWebViewClient(new SiteClient());
        view.setDownloadListener((url, agent, disposition, mime, size) ->
            Toast.makeText(this, "Для скачивания откройте веб-версию в браузере.",
                Toast.LENGTH_LONG).show());
        return view;
    }

    private static boolean trusted(Uri uri) {
        return uri != null && "https".equalsIgnoreCase(uri.getScheme())
            && HOST.equals(uri.getHost()) && uri.getUserInfo() == null
            && (uri.getPort() == -1 || uri.getPort() == 443);
    }

    private final class SiteClient extends WebViewClient {
        @Override
        public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            return !trusted(request.getUrl());
        }

        @Override
        public boolean shouldOverrideUrlLoading(WebView view, String url) {
            return !trusted(Uri.parse(url));
        }

        @Override
        public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
            Uri uri = request.getUrl();
            if (trusted(uri) || "data".equals(uri.getScheme())) {
                return null;
            }
            return new WebResourceResponse("text/plain", "UTF-8", new ByteArrayInputStream(new byte[0]));
        }

        @Override
        public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
            if (request.isForMainFrame()) {
                fail("Не удалось открыть «Сейф вкладов». Проверьте интернет и попробуйте снова.");
            }
        }

        @Override
        public void onReceivedHttpError(WebView view, WebResourceRequest request,
                                        WebResourceResponse response) {
            if (request.isForMainFrame()) {
                fail("Сервер временно недоступен. Попробуйте ещё раз.");
            }
        }

        @Override
        public void onReceivedSslError(WebView view, SslErrorHandler handler, SslError error) {
            handler.cancel();
            fail("Не удалось подтвердить сертификат сервера. Подключение остановлено.");
        }
    }

    private void fail(String text) {
        web.setVisibility(View.GONE);
        message.setText(text);
        notice.setVisibility(View.VISIBLE);
    }

    private void loadHome() {
        notice.setVisibility(View.GONE);
        web.setVisibility(View.VISIBLE);
        web.loadUrl(HOME);
    }

    private void openBrowser() {
        try {
            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(HOME));
            startActivity(intent.addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, "На телефоне не найден браузер.", Toast.LENGTH_SHORT).show();
        }
    }

    @Override
    public void onBackPressed() {
        if (web.isShown() && web.canGoBack()) {
            web.goBack();
        } else {
            super.onBackPressed();
        }
    }
}
