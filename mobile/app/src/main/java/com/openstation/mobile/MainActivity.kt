package com.openstation.mobile

import android.Manifest
import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.app.DownloadManager
import android.bluetooth.BluetoothAdapter
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.util.Base64
import android.util.Log
import android.view.View
import android.webkit.JavascriptInterface
import android.webkit.PermissionRequest
import android.webkit.ValueCallback
import android.webkit.WebChromeClient
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.Button
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ConcurrentLinkedQueue

class MainActivity : Activity(), StationTransportManager.Listener {

    private lateinit var transportDot: View
    private lateinit var transportTitle: TextView
    private lateinit var wifiQuickBtn: TextView
    private lateinit var stationsQuickBtn: TextView

    private lateinit var webView: WebView
    private lateinit var progress: ProgressBar
    private lateinit var errorOverlay: ScrollView
    private lateinit var overlaySpinner: ProgressBar
    private lateinit var errorTitle: TextView
    private lateinit var errorDetail: TextView
    private lateinit var errorUrl: TextView
    private lateinit var retryButton: Button
    private lateinit var changeButton: Button

    private lateinit var store: StationStore
    private lateinit var transport: StationTransportManager
    private var wifiDialog: WifiSetupDialog? = null

    private var panelLoadedOnce = false
    private var promptedWifiOnce = false
    private var promptedBtEnableOnce = false

    private val completedApiResponses = ConcurrentHashMap<Int, String>()
    private val wsIncomingQueue = ConcurrentLinkedQueue<String>()

    private var filePathCallback: ValueCallback<Array<Uri>>? = null
    private var pendingDownload: PendingDownload? = null

    private data class PendingDownload(
        val url: String,
        val userAgent: String?,
        val contentDisposition: String?,
        val mimeType: String?,
        val contentLength: Long,
    )

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        store = StationStore(this)
        transport = StationTransportManager.get(this)

        bindViews()
        setupWebView()

        val explicitUrl = intent?.getStringExtra(IntentKeys.EXTRA_BASE_URL)?.takeIf { it.isNotBlank() }
        val explicitBt = intent?.getStringExtra(IntentKeys.EXTRA_BT_ADDRESS)?.takeIf { it.isNotBlank() }
        val explicitName = intent?.getStringExtra(IntentKeys.EXTRA_STATION_NAME)?.takeIf { it.isNotBlank() }

        ensurePermissionsAndStartConnect(explicitUrl, explicitBt, explicitName)
        PlaybackService.start(this, explicitUrl.orEmpty())
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        if (intent == null) return
        setIntent(intent)
        val explicitUrl = intent.getStringExtra(IntentKeys.EXTRA_BASE_URL)?.takeIf { it.isNotBlank() }
        val explicitBt = intent.getStringExtra(IntentKeys.EXTRA_BT_ADDRESS)?.takeIf { it.isNotBlank() }
        val explicitName = intent.getStringExtra(IntentKeys.EXTRA_STATION_NAME)?.takeIf { it.isNotBlank() }
        if (explicitUrl != null || explicitBt != null) {
            promptedWifiOnce = false
            transport.connectToExplicitStation(explicitUrl, explicitBt, explicitName)
        }
    }

    private fun bindViews() {
        transportDot = findViewById(R.id.transportDot)
        transportTitle = findViewById(R.id.transportTitle)
        wifiQuickBtn = findViewById(R.id.wifiQuickBtn)
        stationsQuickBtn = findViewById(R.id.stationsQuickBtn)

        webView = findViewById(R.id.webView)
        progress = findViewById(R.id.progress)
        errorOverlay = findViewById(R.id.errorOverlay)
        overlaySpinner = findViewById(R.id.overlaySpinner)
        errorTitle = findViewById(R.id.errorTitle)
        errorDetail = findViewById(R.id.errorDetail)
        errorUrl = findViewById(R.id.errorUrl)
        retryButton = findViewById(R.id.retryButton)
        changeButton = findViewById(R.id.changeButton)

        wifiQuickBtn.setOnClickListener { openWifiConfigurator() }
        stationsQuickBtn.setOnClickListener { changeStation() }
        retryButton.setOnClickListener { onRetryClicked() }
        changeButton.setOnClickListener { changeStation() }
    }

    private fun ensurePermissionsAndStartConnect(
        explicitUrl: String? = null,
        explicitBt: String? = null,
        explicitName: String? = null,
    ) {
        val needed = ArrayList<String>()
        for (p in BluetoothStationClient.requiredPermissions()) {
            if (checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) {
                needed.add(p)
            }
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            needed.add(Manifest.permission.POST_NOTIFICATIONS)
        }
        if (needed.isNotEmpty()) {
            requestPermissions(needed.toTypedArray(), REQUEST_BT_PERMISSIONS)
        } else {
            maybePromptEnableBluetooth()
        }

        if (explicitUrl != null || explicitBt != null) {
            transport.connectToExplicitStation(explicitUrl, explicitBt, explicitName)
        } else {
            transport.startAutoConnect()
        }
    }

    @SuppressLint("MissingPermission")
    private fun maybePromptEnableBluetooth() {
        if (promptedBtEnableOnce) return
        if (!BluetoothStationClient.hasPermissions(this)) return
        val adapter = transport.btClient.getAdapter() ?: return
        if (!adapter.isEnabled) {
            promptedBtEnableOnce = true
            try {
                startActivityForResult(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), REQUEST_ENABLE_BT)
            } catch (_: Throwable) {}
        }
    }

    private fun onRetryClicked() {
        if (!BluetoothStationClient.hasPermissions(this)) {
            requestPermissions(BluetoothStationClient.requiredPermissions(), REQUEST_BT_PERMISSIONS)
            return
        }
        val adapter = transport.btClient.getAdapter()
        if (adapter != null && !adapter.isEnabled) {
            promptedBtEnableOnce = false
            maybePromptEnableBluetooth()
            return
        }
        transport.startAutoConnect()
    }

    private fun openWifiConfigurator() {
        val snap = transport.snapshot()
        if (!snap.isConnected) {
            Toast.makeText(this, "Дождитесь подключения к станции по Bluetooth или Wi-Fi", Toast.LENGTH_SHORT).show()
            onRetryClicked()
            return
        }
        if (wifiDialog == null) {
            wifiDialog = WifiSetupDialog(this, transport)
        }
        wifiDialog?.show()
    }

    // --- StationTransportManager.Listener ------------------------------------

    override fun onTransportStateChanged(snapshot: StationTransportManager.ConnectionSnapshot) {
        if (isFinishing || isDestroyed) return

        // Update top bar dot, title, and Wi-Fi quick button
        when (snapshot.mode) {
            StationTransportManager.TransportMode.BLUETOOTH_AND_WIFI -> {
                transportDot.setBackgroundResource(R.drawable.bg_dot_ok)
                val ipShort = snapshot.wifiIp.ifBlank { snapshot.lanBaseUrl.removePrefix("http://") }
                transportTitle.text = "${snapshot.stationName} · BT + Wi-Fi ($ipShort)"
            }
            StationTransportManager.TransportMode.WIFI -> {
                transportDot.setBackgroundResource(R.drawable.bg_dot_ok)
                val ipShort = snapshot.wifiIp.ifBlank { snapshot.lanBaseUrl.removePrefix("http://") }
                transportTitle.text = "${snapshot.stationName} · Wi-Fi ($ipShort)"
            }
            StationTransportManager.TransportMode.BLUETOOTH -> {
                transportDot.setBackgroundResource(R.drawable.bg_dot_ok)
                transportTitle.text = "${snapshot.stationName} · Bluetooth"
            }
            StationTransportManager.TransportMode.SEARCHING -> {
                transportDot.setBackgroundResource(R.drawable.bg_dot_warn)
                transportTitle.text = getString(R.string.searching_station_short)
            }
            StationTransportManager.TransportMode.DISCONNECTED -> {
                transportDot.setBackgroundResource(R.drawable.bg_dot_idle)
                transportTitle.text = getString(R.string.no_connection_title)
            }
        }

        if (snapshot.isConnected && !snapshot.wifiConnected && snapshot.mode == StationTransportManager.TransportMode.BLUETOOTH) {
            wifiQuickBtn.text = getString(R.string.wifi_setup_needed_label)
            wifiQuickBtn.setTextColor(getColor(R.color.warning))
        } else if (snapshot.wifiSsid.isNotBlank()) {
            wifiQuickBtn.text = "Wi-Fi: ${snapshot.wifiSsid.take(12)}"
            wifiQuickBtn.setTextColor(getColor(R.color.accent))
        } else {
            wifiQuickBtn.text = getString(R.string.wifi_button_label)
            wifiQuickBtn.setTextColor(getColor(R.color.accent))
        }

        if (snapshot.isConnected) {
            errorOverlay.visibility = View.GONE
            if (!panelLoadedOnce) {
                panelLoadedOnce = true
                loadVirtualStationUi()
            }
            PlaybackService.start(this, snapshot.lanBaseUrl)

            // Freshly flashed station connected over Bluetooth with NO Wi-Fi:
            // automatically open the Wi-Fi setup sheet once so the user can pick their router right away!
            if (!promptedWifiOnce &&
                snapshot.mode == StationTransportManager.TransportMode.BLUETOOTH &&
                !snapshot.wifiConnected &&
                snapshot.wifiIp.isBlank()
            ) {
                promptedWifiOnce = true
                webView.postDelayed({
                    if (!isFinishing && !isDestroyed && !transport.snapshot().wifiConnected) {
                        openWifiConfigurator()
                    }
                }, 700L)
            }
        } else if (!panelLoadedOnce) {
            errorOverlay.visibility = View.VISIBLE
            val searching = snapshot.mode == StationTransportManager.TransportMode.SEARCHING
            overlaySpinner.visibility = if (searching) View.VISIBLE else View.GONE
            errorTitle.text = getString(
                if (searching) R.string.auto_connect_title else R.string.no_connection_title
            )
            errorDetail.text = snapshot.statusHint
            errorUrl.text = if (!BluetoothStationClient.hasPermissions(this)) {
                "Требуется разрешение Bluetooth"
            } else if (!transport.btClient.isAdapterEnabled()) {
                "Bluetooth на телефоне выключен"
            } else {
                "Автопоиск BLE / Classic BT + mDNS"
            }
        }
    }

    override fun onTelemetryMessage(rawWsJson: String) {
        if (isFinishing || isDestroyed || !panelLoadedOnce) return
        // Bound queue size if WebView is backgrounded
        while (wsIncomingQueue.size > 16) {
            wsIncomingQueue.poll()
        }
        wsIncomingQueue.offer(rawWsJson)
        runOnUiThread {
            if (!isFinishing && !isDestroyed && this::webView.isInitialized) {
                webView.evaluateJavascript("window.__osmFlushWs && window.__osmFlushWs();", null)
            }
        }
    }

    // --- Virtual Origin WebView + Native JS Bridge ---------------------------

    inner class NativeJsBridge {
        @JavascriptInterface
        fun apiRequest(
            reqId: Int,
            method: String,
            pathWithQuery: String,
            contentType: String,
            body: String,
            isBase64: Boolean,
        ) {
            transport.executeApiAsync(method, pathWithQuery, contentType, body, isBase64) { res ->
                val packed = JSONObject()
                    .put("s", res.status)
                    .put("ct", res.contentType)
                    .put("b", res.body)
                    .put("b64", res.isBase64)
                    .toString()
                completedApiResponses[reqId] = packed
                runOnUiThread {
                    if (!isFinishing && !isDestroyed && this@MainActivity::webView.isInitialized) {
                        webView.evaluateJavascript(
                            "window.__osmNotifyApi && window.__osmNotifyApi($reqId);",
                            null
                        )
                    } else {
                        completedApiResponses.remove(reqId)
                    }
                }
            }
        }

        @JavascriptInterface
        fun takeResponse(reqId: Int): String =
            completedApiResponses.remove(reqId).orEmpty()

        @JavascriptInterface
        fun wsOpen(@Suppress("UNUSED_PARAMETER") wsId: Int) {
            // Force an immediate status refresh when the Web UI opens /ws
            transport.executeApiAsync("GET", "/api/status") { res ->
                if (res.status == 200 && res.body.startsWith("{")) {
                    try {
                        val env = JSONObject()
                            .put("type", "telemetry")
                            .put("data", JSONObject(res.body))
                            .toString()
                        onTelemetryMessage(env)
                    } catch (_: Throwable) {}
                }
            }
        }

        @JavascriptInterface
        fun wsSend(@Suppress("UNUSED_PARAMETER") wsId: Int, data: String) {
            transport.sendWsText(data)
        }

        @JavascriptInterface
        fun wsClose(@Suppress("UNUSED_PARAMETER") wsId: Int) = Unit

        @JavascriptInterface
        fun takeWsMessage(): String =
            wsIncomingQueue.poll().orEmpty()

        @JavascriptInterface
        fun openWifiSetup() {
            runOnUiThread { openWifiConfigurator() }
        }

        @JavascriptInterface
        fun openStationPicker() {
            runOnUiThread { changeStation() }
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun setupWebView() {
        val settings = webView.settings
        settings.javaScriptEnabled = true
        settings.domStorageEnabled = true
        settings.databaseEnabled = true
        settings.loadsImagesAutomatically = true
        settings.javaScriptCanOpenWindowsAutomatically = true
        settings.setSupportMultipleWindows(false)
        settings.mediaPlaybackRequiresUserGesture = true
        settings.useWideViewPort = true
        settings.loadWithOverviewMode = true
        settings.setSupportZoom(false)
        settings.builtInZoomControls = false
        settings.displayZoomControls = false
        settings.setTextZoom(100)
        settings.defaultTextEncodingName = "UTF-8"
        settings.cacheMode = WebSettings.LOAD_NO_CACHE
        settings.mixedContentMode = WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE
        settings.allowFileAccess = false
        settings.allowContentAccess = true
        settings.userAgentString = settings.userAgentString +
            " OpenStationMobile/" + BuildConfig.VERSION_NAME

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            @Suppress("DEPRECATION")
            settings.setForceDark(WebSettings.FORCE_DARK_OFF)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            settings.setAlgorithmicDarkeningAllowed(false)
        }

        webView.setBackgroundColor(getColor(R.color.bg))
        webView.overScrollMode = View.OVER_SCROLL_NEVER
        webView.isScrollbarFadingEnabled = true
        webView.addJavascriptInterface(NativeJsBridge(), "OpenStationNative")

        webView.webViewClient = object : WebViewClient() {
            override fun shouldInterceptRequest(
                view: WebView?,
                request: WebResourceRequest?,
            ): WebResourceResponse? {
                val uri = request?.url ?: return null
                val host = uri.host?.lowercase().orEmpty()
                if (host != VIRTUAL_HOST) return null
                return serveVirtualResource(uri)
            }

            override fun onPageStarted(view: WebView?, url: String?, favicon: Bitmap?) {
                progress.visibility = View.VISIBLE
                progress.progress = 0
            }

            override fun onPageFinished(view: WebView?, url: String?) {
                progress.visibility = View.GONE
                injectEnhancements(view)
            }

            override fun shouldOverrideUrlLoading(
                view: WebView?,
                request: WebResourceRequest?,
            ): Boolean {
                if (request?.isForMainFrame != true) return false
                return handleUrl(request.url?.toString().orEmpty())
            }
        }

        webView.webChromeClient = object : WebChromeClient() {
            override fun onProgressChanged(view: WebView?, newProgress: Int) {
                progress.progress = newProgress
                if (newProgress >= 100) {
                    progress.visibility = View.GONE
                }
            }

            override fun onShowFileChooser(
                webView: WebView?,
                filePathCallback: ValueCallback<Array<Uri>>?,
                fileChooserParams: FileChooserParams?,
            ): Boolean {
                this@MainActivity.filePathCallback?.onReceiveValue(null)
                this@MainActivity.filePathCallback = filePathCallback
                val intent = try { fileChooserParams?.createIntent() } catch (_: Exception) { null }
                if (intent == null) {
                    this@MainActivity.filePathCallback = null
                    return false
                }
                return try {
                    startActivityForResult(intent, REQUEST_FILE)
                    true
                } catch (_: Exception) {
                    this@MainActivity.filePathCallback = null
                    false
                }
            }

            override fun onPermissionRequest(request: PermissionRequest?) {
                request?.deny()
            }

            override fun onConsoleMessage(consoleMessage: android.webkit.ConsoleMessage?): Boolean {
                Log.d("OpenStationWeb", "${consoleMessage?.message()} @${consoleMessage?.lineNumber()}")
                return true
            }
        }

        webView.setDownloadListener { url, userAgent, contentDisposition, mimeType, contentLength ->
            onDownloadRequested(url.orEmpty(), userAgent, contentDisposition, mimeType, contentLength)
        }
    }

    private fun loadVirtualStationUi() {
        progress.visibility = View.VISIBLE
        progress.progress = 0
        webView.loadUrl(VIRTUAL_ORIGIN)
    }

    private fun serveVirtualResource(uri: Uri): WebResourceResponse {
        val rawPath = uri.path.orEmpty().ifEmpty { "/" }
        if (rawPath == "/__osm_bridge.js") {
            return WebResourceResponse(
                "application/javascript",
                "UTF-8",
                ByteArrayInputStream(WebBridgeJs.SCRIPT.toByteArray(Charsets.UTF_8))
            )
        }

        // Direct GET /api/... resources (e.g. <img src="/api/...">)
        if (rawPath.startsWith("/api/")) {
            val pq = rawPath + (uri.encodedQuery?.let { "?$it" } ?: "")
            val res = transport.executeApi("GET", pq)
            val bytes = if (res.isBase64) {
                Base64.decode(res.body, Base64.DEFAULT)
            } else {
                res.body.toByteArray(Charsets.UTF_8)
            }
            val mime = res.contentType.substringBefore(';').trim().ifEmpty { "application/json" }
            return WebResourceResponse(
                mime,
                if (res.isBase64) null else "UTF-8",
                res.status.coerceIn(200, 599),
                if (res.status in 200..299) "OK" else "ERR",
                mapOf("Cache-Control" to "no-store"),
                ByteArrayInputStream(bytes)
            )
        }

        val normalized = when (rawPath) {
            "/", "" -> "index.html"
            else -> rawPath.trimStart('/')
        }
        val mime = guessMimeType(normalized)

        // Prefer live LAN static file when LAN is active (picks up future OTA Web UI changes),
        // with instant fallback to the bundled `assets/web_ui/` copy (works offline over Bluetooth!).
        val rawBytes: ByteArray = transport.fetchLanStaticAsset("/$normalized")?.second
            ?: readBundledWebAsset(normalized)
            ?: return WebResourceResponse(
                "text/plain",
                "UTF-8",
                404,
                "Not Found",
                emptyMap(),
                ByteArrayInputStream("Not found: $normalized".toByteArray(Charsets.UTF_8))
            )

        val finalBytes = if (mime == "text/html") {
            injectBridgeScriptTag(rawBytes)
        } else {
            rawBytes
        }
        return WebResourceResponse(
            mime,
            if (mime.startsWith("text/") || mime.contains("javascript") || mime.contains("json") || mime.contains("svg")) "UTF-8" else null,
            200,
            "OK",
            mapOf("Cache-Control" to "no-cache"),
            ByteArrayInputStream(finalBytes)
        )
    }

    private fun readBundledWebAsset(relPath: String): ByteArray? {
        if (relPath.contains("..")) return null
        return try {
            assets.open("web_ui/$relPath").use { it.readBytes() }
        } catch (_: Throwable) {
            null
        }
    }

    private fun injectBridgeScriptTag(htmlBytes: ByteArray): ByteArray {
        val html = String(htmlBytes, Charsets.UTF_8)
        if (html.contains("/__osm_bridge.js")) return htmlBytes
        val tag = """<script src="/__osm_bridge.js"></script>"""
        val headIdx = html.indexOf("<head>", ignoreCase = true)
        val patched = if (headIdx >= 0) {
            val insertAt = headIdx + "<head>".length
            html.substring(0, insertAt) + tag + html.substring(insertAt)
        } else {
            tag + html
        }
        return patched.toByteArray(Charsets.UTF_8)
    }

    private fun guessMimeType(path: String): String {
        val lower = path.lowercase()
        return when {
            lower.endsWith(".html") || lower.endsWith(".htm") -> "text/html"
            lower.endsWith(".js") || lower.endsWith(".mjs") -> "application/javascript"
            lower.endsWith(".css") -> "text/css"
            lower.endsWith(".svg") -> "image/svg+xml"
            lower.endsWith(".png") -> "image/png"
            lower.endsWith(".jpg") || lower.endsWith(".jpeg") -> "image/jpeg"
            lower.endsWith(".webp") -> "image/webp"
            lower.endsWith(".ico") -> "image/x-icon"
            lower.endsWith(".json") -> "application/json"
            else -> "application/octet-stream"
        }
    }

    private fun injectEnhancements(view: WebView?) {
        val js = """
            (function () {
              try {
                window.__OPENSTATION_MOBILE__ = {
                  version: '${BuildConfig.VERSION_NAME}',
                  platform: 'android',
                  bluetoothBridge: true
                };
                if (!document.getElementById('osm-mobile-style')) {
                  var style = document.createElement('style');
                  style.id = 'osm-mobile-style';
                  style.textContent = `
                    html,body{overscroll-behavior-y:contain}
                    #musicLoginCard[hidden],#tmTimerFields[hidden]{display:none!important}
                    #playerTrackTitle,#playerTrackArtist,.mini-title,.mini-artist,.player__legend__title,.player__legend__sub-title{display:block!important;width:auto!important;max-width:100%!important;min-width:0!important;white-space:nowrap!important;overflow-x:auto!important;overflow-y:hidden!important;text-overflow:clip!important;overflow-wrap:normal!important;word-break:normal!important;scrollbar-width:none;-ms-overflow-style:none}
                    .appbar{flex-wrap:nowrap!important;min-width:0}
                    .badges{flex:0 1 auto;min-width:0;max-width:100%;flex-wrap:nowrap!important;overflow-x:auto!important;overflow-y:hidden!important;overscroll-behavior-x:contain;touch-action:pan-x;-webkit-overflow-scrolling:touch;scrollbar-width:none;-ms-overflow-style:none;scroll-snap-type:x proximity;padding-bottom:2px}
                    .badges::-webkit-scrollbar{display:none}
                    .badges>*{flex:0 0 auto!important}
                    .glass-content--inline{min-width:0!important;width:100%!important}
                    .player{min-width:0!important;max-width:100%!important;overflow:hidden!important}
                    .player__thumb,.player__legend{min-width:0!important;max-width:100%!important}
                    .player__thumb{flex:1 1 16rem!important;justify-content:flex-start!important;overflow:hidden!important}
                    .player__legend{flex:1 1 0!important;overflow:hidden!important}
                    .player__img{flex:0 0 auto}
                    .player__controls{flex:1 1 auto!important}
                    #playerTrackTitle::-webkit-scrollbar,#playerTrackArtist::-webkit-scrollbar,.mini-title::-webkit-scrollbar,.mini-artist::-webkit-scrollbar,.player__legend__title::-webkit-scrollbar,.player__legend__sub-title::-webkit-scrollbar{display:none}
                    @media (max-width:760px){
                      input,select,textarea{font-size:16px!important}
                      .bottom-nav{display:grid!important;grid-template-columns:repeat(5,minmax(0,1fr))!important;align-items:center!important;width:100%!important;max-width:100vw!important;padding:4px 2px max(6px,env(safe-area-inset-bottom))!important;box-sizing:border-box!important;overflow:visible!important;overscroll-behavior:none}
                      .bottom-nav button{display:flex!important;flex-direction:column!important;align-items:center!important;justify-content:center!important;min-width:0!important;width:100%!important;height:auto!important;min-height:48px!important;padding:2px 1px!important;gap:2px!important;box-sizing:border-box!important;overflow:visible!important;font-size:0.64rem!important;line-height:1.1!important}
                      .bottom-nav button>span:not(.pill){display:block!important;max-width:100%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
                      .bottom-nav #mobTabAlice{overflow:visible!important}
                      .bottom-nav #mobTabAlice .pill{margin-top:-8px!important;width:38px!important;height:38px!important;border-radius:50%!important;flex:none!important}
                      .mini-bottom{max-width:calc(100vw - 20px);box-sizing:border-box;overflow:hidden}
                      .mini-bottom .mini-meta{min-width:0!important;flex:1 1 0!important;overflow:hidden!important}
                      .mini-bottom .mini-ctrls{flex:0 0 auto!important}
                      .player__legend{min-width:0!important;flex:1 1 0!important}
                      .player__legend__title,.player__legend__sub-title{overflow-wrap:anywhere;word-break:break-word}
                    }
                    @media (max-width:420px){
                      .player{gap:10px}
                      .player__img{width:4.2rem;height:4.2rem}
                      .player__legend__title{font-size:1rem}
                      .player__legend__sub-title{font-size:.82rem}
                      .player__controls{gap:8px}
                      .player__controls__play{width:46px;height:46px}
                      .player__btn{padding:8px}
                      .mini-bottom{left:6px;right:6px;max-width:calc(100vw - 12px);padding:0 6px 0 8px;gap:8px}
                      .mini-bottom .mini-cover{width:36px;height:36px}
                      .mini-bottom .mini-ctrls .icon-btn{width:30px;height:30px}
                      .mini-bottom .mini-play{width:36px;height:36px}
                      .mini-bottom .mini-title{font-size:.8rem}
                      .mini-bottom .mini-artist{font-size:.68rem}
                    }
                    @media (max-width:360px){
                      .player{gap:8px}
                      .player__thumb{gap:.6rem}
                      .player__img{width:3.6rem;height:3.6rem}
                      .player__legend__title{font-size:.95rem}
                      .player__legend__sub-title{font-size:.78rem}
                      .player__controls{gap:4px}
                      .mini-bottom{left:4px;right:4px;max-width:calc(100vw - 8px);padding:0 5px 0 7px;gap:6px}
                      .mini-bottom .mini-cover{width:32px;height:32px}
                      .mini-bottom .mini-ctrls .icon-btn{width:28px;height:28px}
                      .mini-bottom .mini-play{width:34px;height:34px}
                      .mini-bottom .mini-title{font-size:.76rem}
                      .mini-bottom .mini-artist{font-size:.64rem}
                    }
                    @media (max-width:640px){
                      .player__thumb{flex:0 0 auto!important;width:100%!important;height:auto!important}
                      .player__controls{flex:0 0 auto!important;width:100%!important}
                      .player__legend{flex:1 1 0!important;min-width:0!important}
                    }
                  `;
                  document.head.appendChild(style);
                }
                if (!window.__osmNavScrollBound) {
                  window.__osmNavScrollBound = true;
                  var nav = document.querySelector('.bottom-nav');
                  if (nav) {
                    var lastActive = null;
                    var ensureActive = function () {
                      if (nav.scrollWidth <= nav.clientWidth + 4) return;
                      var active = nav.querySelector('.tab.active');
                      if (active && active !== lastActive) {
                        lastActive = active;
                        try {
                          active.scrollIntoView({inline: 'center', block: 'nearest', behavior: 'smooth'});
                        } catch (e) {
                          try { active.scrollIntoView(); } catch (e2) {}
                        }
                      }
                    };
                    try {
                      new MutationObserver(ensureActive).observe(nav, {
                        subtree: true,
                        attributes: true,
                        attributeFilter: ['class']
                      });
                    } catch (e) {}
                    nav.addEventListener('click', function (event) {
                      var tab = event.target && event.target.closest
                        ? event.target.closest('.tab')
                        : null;
                      if (tab) setTimeout(ensureActive, 0);
                    }, true);
                    ensureActive();
                  }
                }
                try {
                  if (!window.__osmSwipeBound) {
                    window.__osmSwipeBound = true;
                    var swipeSkip = 'input,select,textarea,button,a,label,summary,[contenteditable],.eq-sliders-row,.badges,.appbar,.tabs,.bottom-nav,.mini-bottom,.mini-player,.player__legend__title,.player__legend__sub-title,.mini-title,.mini-artist,#playerTrackTitle,#playerTrackArtist';
                    var switchTab = function (dir) {
                      var nodes = document.querySelectorAll('.bottom-nav .tab');
                      var tabs = [];
                      for (var i = 0; i < nodes.length; i++) tabs.push(nodes[i]);
                      if (!tabs.length) return;
                      var idx = -1;
                      for (var j = 0; j < tabs.length; j++) {
                        if (tabs[j].classList.contains('active')) { idx = j; break; }
                      }
                      if (idx < 0) idx = 0;
                      var next = (idx + dir + tabs.length) % tabs.length;
                      tabs[next].click();
                      var scroller = document.querySelector('.content');
                      if (scroller) scroller.scrollTop = 0;
                      try { window.scrollTo({top: 0, behavior: 'smooth'}); } catch (e) {}
                    };
                    var bindSwipe = function () {
                      var surface = document.querySelector('.content') || document.querySelector('.main');
                      if (!surface || surface.__osmSwipeBound) return;
                      surface.__osmSwipeBound = true;
                      var sx = 0, sy = 0, st = 0, active = false;
                      surface.addEventListener('touchstart', function (event) {
                        active = false;
                        if (!event.touches || event.touches.length !== 1) return;
                        var target = event.target;
                        if (target && target.closest && target.closest(swipeSkip)) return;
                        var touch = event.touches[0];
                        sx = touch.clientX; sy = touch.clientY; st = Date.now(); active = true;
                      }, {passive: true});
                      surface.addEventListener('touchend', function (event) {
                        if (!active) return;
                        active = false;
                        if (!event.changedTouches || !event.changedTouches.length) return;
                        if (Date.now() - st > 900) return;
                        var touch = event.changedTouches[0];
                        var dx = touch.clientX - sx, dy = touch.clientY - sy;
                        if (Math.abs(dx) < 64 || Math.abs(dx) < Math.abs(dy) * 1.4) return;
                        switchTab(dx < 0 ? 1 : -1);
                      }, {passive: true});
                    };
                    bindSwipe();
                    setInterval(bindSwipe, 2500);
                  }
                } catch (e) {}
              } catch (e) {}
            })();
        """.trimIndent()
        view?.evaluateJavascript(js, null)
    }

    private fun handleUrl(url: String): Boolean {
        if (url.isBlank()) return false
        if (url.startsWith("http://$VIRTUAL_HOST") || url.startsWith("https://$VIRTUAL_HOST")) {
            return false
        }
        if (url.startsWith("about:") || url.startsWith("javascript:")) {
            return false
        }
        return try {
            startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)))
            true
        } catch (_: Exception) {
            Toast.makeText(this, R.string.external_link_error, Toast.LENGTH_SHORT).show()
            true
        }
    }

    private fun changeStation() {
        val snap = transport.snapshot()
        val address = try {
            if (snap.lanBaseUrl.isNotBlank()) StationAddress.parse(snap.lanBaseUrl, null) else null
        } catch (_: Exception) {
            null
        }
        val intent = Intent(this, SetupActivity::class.java)
            .putExtra(IntentKeys.EXTRA_FROM_MAIN, true)
        if (address != null) {
            intent.putExtra(
                IntentKeys.EXTRA_PREFILL_HOST,
                if (address.host.contains(':')) "[${address.host}]" else address.host
            )
            intent.putExtra(IntentKeys.EXTRA_PREFILL_PORT, address.port)
        }
        startActivityForResult(intent, REQUEST_CHANGE)
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        if (requestCode == REQUEST_FILE) {
            val callback = filePathCallback
            filePathCallback = null
            callback?.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(resultCode, data))
            return
        }
        if (requestCode == REQUEST_ENABLE_BT) {
            transport.startAutoConnect()
            return
        }
        if (requestCode == REQUEST_CHANGE && resultCode == RESULT_OK) {
            val baseUrl = data?.getStringExtra(IntentKeys.EXTRA_BASE_URL)
            val btAddr = data?.getStringExtra(IntentKeys.EXTRA_BT_ADDRESS)
            val name = data?.getStringExtra(IntentKeys.EXTRA_STATION_NAME)
            promptedWifiOnce = false
            transport.connectToExplicitStation(baseUrl, btAddr, name)
            return
        }
        super.onActivityResult(requestCode, resultCode, data)
    }

    private fun onDownloadRequested(
        url: String,
        userAgent: String?,
        contentDisposition: String?,
        mimeType: String?,
        contentLength: Long,
    ) {
        val realUrl = if (url.startsWith("http://$VIRTUAL_HOST") && transport.snapshot().lanBaseUrl.isNotBlank()) {
            transport.snapshot().lanBaseUrl + url.removePrefix("http://$VIRTUAL_HOST")
        } else {
            url
        }
        if (!realUrl.startsWith("http://") && !realUrl.startsWith("https://")) {
            Toast.makeText(this, R.string.download_failed, Toast.LENGTH_SHORT).show()
            return
        }
        val download = PendingDownload(realUrl, userAgent, contentDisposition, mimeType, contentLength)
        if (Build.VERSION.SDK_INT in 23..28 &&
            checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) != PackageManager.PERMISSION_GRANTED
        ) {
            pendingDownload = download
            requestPermissions(arrayOf(Manifest.permission.WRITE_EXTERNAL_STORAGE), REQUEST_STORAGE)
            return
        }
        enqueueDownload(download)
    }

    private fun enqueueDownload(download: PendingDownload) {
        try {
            val fileName = android.webkit.URLUtil.guessFileName(
                download.url,
                download.contentDisposition,
                download.mimeType ?: "application/octet-stream"
            )
            val request = DownloadManager.Request(Uri.parse(download.url))
                .setTitle(fileName)
                .setDescription(getString(R.string.downloading, fileName))
                .setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED)
                .setDestinationInExternalPublicDir(Environment.DIRECTORY_DOWNLOADS, fileName)
                .setMimeType(download.mimeType ?: "application/octet-stream")
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                request.setAllowedOverMetered(true)
            }
            request.setAllowedOverRoaming(true)
            if (!download.userAgent.isNullOrBlank()) {
                request.addRequestHeader("User-Agent", download.userAgent)
            }
            val manager = getSystemService(Context.DOWNLOAD_SERVICE) as DownloadManager
            manager.enqueue(request)
            Toast.makeText(this, R.string.download_started, Toast.LENGTH_SHORT).show()
        } catch (_: Exception) {
            Toast.makeText(this, R.string.download_failed, Toast.LENGTH_SHORT).show()
        } finally {
            pendingDownload = null
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        if (requestCode == REQUEST_BT_PERMISSIONS) {
            maybePromptEnableBluetooth()
            transport.startAutoConnect()
            return
        }
        if (requestCode == REQUEST_STORAGE) {
            val download = pendingDownload
            if (grantResults.isNotEmpty() &&
                grantResults[0] == PackageManager.PERMISSION_GRANTED &&
                download != null
            ) {
                enqueueDownload(download)
            } else {
                pendingDownload = null
                Toast.makeText(this, R.string.permission_denied, Toast.LENGTH_SHORT).show()
            }
            return
        }
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
    }

    override fun onBackPressed() {
        if (this::webView.isInitialized && webView.canGoBack()) {
            webView.goBack()
            return
        }
        AlertDialog.Builder(this)
            .setTitle(R.string.back_dialog_title)
            .setMessage(R.string.back_dialog_message)
            .setPositiveButton(R.string.wifi_setup_menu) { _, _ -> openWifiConfigurator() }
            .setNeutralButton(R.string.change_station) { _, _ -> changeStation() }
            .setNegativeButton(R.string.exit) { _, _ -> finish() }
            .show()
    }

    override fun onStart() {
        super.onStart()
        transport.addListener(this)
    }

    override fun onStop() {
        transport.removeListener(this)
        super.onStop()
    }

    override fun onResume() {
        super.onResume()
        if (this::webView.isInitialized) {
            webView.onResume()
        }
        if (!transport.snapshot().isConnected) {
            transport.startAutoConnect()
        }
    }

    override fun onPause() {
        if (this::webView.isInitialized) {
            webView.onPause()
        }
        super.onPause()
    }

    override fun onDestroy() {
        wifiDialog?.dismiss()
        wifiDialog = null
        if (this::webView.isInitialized) {
            webView.stopLoading()
            webView.destroy()
        }
        super.onDestroy()
    }

    companion object {
        private const val VIRTUAL_HOST = "openstation.local"
        private const val VIRTUAL_ORIGIN = "http://openstation.local/"
        private const val REQUEST_CHANGE = 1001
        private const val REQUEST_FILE = 1002
        private const val REQUEST_STORAGE = 1003
        private const val REQUEST_BT_PERMISSIONS = 1005
        private const val REQUEST_ENABLE_BT = 1006
    }
}
