package com.openstation.launcher

import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.text.TextUtils
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.LinearLayout.LayoutParams as RowParams
import android.widget.ScrollView
import android.widget.TextView
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale
import kotlin.concurrent.thread
import kotlin.math.roundToInt

/** Native TV controls for the station's local Zigbee coordinator. Only OK sends a command. */
class ZigbeeScreen(context: Context, private val onClose: () -> Unit) : FrameLayout(context) {
    private val ui = Handler(Looper.getMainLooper())
    private val poll = Runnable { request() }
    private var generation = 0
    private var reading = false
    private var sending = false
    private val rows = linkedMapOf<String, TextView>()
    private var devices = emptyList<ZigbeeTvDevice>()
    private var selected: ZigbeeTvDevice? = null

    private val network = label("Подключаемся к Zigbee…", 14)
    private val message = label("", 13)
    private val refresh = button("Обновить") { request() }
    private val close = button("Закрыть", onClose)
    private val list = column()
    private val panel = column()
    private val title = label("Устройства Zigbee", 19, true)
    private val state = label("", 14)
    private val power = button("") { selected?.let { send(it.powerCommand) } }
    private val brightness = button("") { send("brightness", level) }
    private val hue = button("") { send("color", rgb = previewColor()) }
    private val saturation = button("") { send("color", rgb = previewColor()) }
    private val temperature = button("") { send("color_temp", ZigbeeTvDevice.mireds(kelvin)) }
    private val palette = LinearLayout(context)
    private val colors = linkedMapOf(
        "#FF0000" to "Красный", "#FF8000" to "Оранжевый", "#FFDF00" to "Жёлтый",
        "#00FF00" to "Зелёный", "#00DFFF" to "Голубой", "#0000FF" to "Синий",
        "#8000FF" to "Фиолетовый", "#FF0090" to "Розовый", "#FFFFFF" to "Белый"
    )
    private val swatches = colors.map { (color, name) ->
        button("") { send("color", rgb = color) }.apply {
            contentDescription = name
            setCompoundDrawables(null, dot(color, 24), null, null)
            setPadding(0, dp(7), 0, 0)
        }
    }
    private val controls = listOf(listOf(power), listOf(brightness), swatches,
        listOf(hue), listOf(saturation), listOf(temperature))
    private var level = 100
    private var degrees = 0
    private var percent = 100
    private var kelvin = 4000

    init {
        val root = column().apply { setPadding(dp(22), dp(16), dp(22), dp(14)) }
        LiquidGlassKit.applyGlass(root, radiusDp = 24f, baseTint = Color.parseColor("#EE080D18"))
        addView(root, LayoutParams(-1, -1))
        root.addView(LinearLayout(context).apply {
            gravity = Gravity.CENTER_VERTICAL
            addView(label("Умный дом", 23, true))
            addView(network, RowParams(0, -2, 1f).apply { marginStart = dp(18) })
            addView(refresh, RowParams(-2, dp(38)))
            addView(close, RowParams(-2, dp(38)).apply { marginStart = dp(8) })
        })
        root.addView(LinearLayout(context).apply {
            addView(ScrollView(context).apply {
                isFocusable = false
                isVerticalScrollBarEnabled = false
                addView(list)
            }, RowParams(dp(274), -1).apply { marginEnd = dp(14) })
            addView(ScrollView(context).apply {
                isFillViewport = true
                isFocusable = false
                addView(panel)
            }, RowParams(0, -1, 1f))
        }, RowParams(-1, 0, 1f).apply { topMargin = dp(14) })
        root.addView(message, RowParams(-1, dp(26)))
        LiquidGlassKit.applyGlass(panel, radiusDp = 19f, baseTint = Color.parseColor("#451B2E49"))
        panel.setPadding(dp(15), dp(12), dp(15), dp(12))
        panel.addView(LinearLayout(context).apply {
            gravity = Gravity.CENTER_VERTICAL
            addView(title, RowParams(0, -2, 1f).apply { marginEnd = dp(8) })
            addView(power, RowParams(-2, dp(38)))
        }, RowParams(-1, dp(38)))
        panel.addView(state, RowParams(-1, -2).apply { topMargin = dp(3) })
        swatches.forEachIndexed { index, swatch ->
            palette.addView(swatch, RowParams(0, -1, 1f).apply { if (index > 0) marginStart = dp(5) })
        }
        for (row in listOf(brightness, palette, hue, saturation, temperature)) {
            row.minimumHeight = dp(39)
            panel.addView(row, RowParams(-1, if (row === palette) dp(39) else -2).apply { topMargin = dp(7) })
        }
        showDevice(null)
        state.text = "Получаем список устройств…"
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        if (visibility == VISIBLE) request() else stopPolling()
    }

    override fun onDetachedFromWindow() {
        stopPolling()
        super.onDetachedFromWindow()
    }

    private fun stopPolling() {
        generation++
        reading = false
        sending = false
        ui.removeCallbacksAndMessages(null)
    }

    fun focusFirst() {
        (rows.values.firstOrNull() ?: refresh).requestFocus()
    }

    fun backToDevices(): Boolean {
        if (!panel.hasFocus()) return false
        return rows[selected?.ieee]?.requestFocus() == true
    }

    // Keep arrow navigation predictable even with nested ScrollViews.
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val key = event.keyCode
        if (key !in KeyEvent.KEYCODE_DPAD_UP..KeyEvent.KEYCODE_DPAD_RIGHT) return super.dispatchKeyEvent(event)
        if (event.action != KeyEvent.ACTION_DOWN) return true
        val current = findFocus()
        val horizontal = key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT
        val delta = if (key == KeyEvent.KEYCODE_DPAD_UP || key == KeyEvent.KEYCODE_DPAD_LEFT) -1 else 1
        val actions = controls.filter { it.first().isShown }
        val index = rows.values.indexOf(current)
        when {
            current == refresh || current == close -> when {
                horizontal -> (if (delta < 0) refresh else close).requestFocus()
                delta > 0 -> rows[selected?.ieee]?.requestFocus()
            }
            index >= 0 -> when {
                horizontal && delta > 0 -> actions.firstOrNull()?.first()?.requestFocus()
                !horizontal && index + delta < 0 -> refresh.requestFocus()
                !horizontal -> rows.values.elementAtOrNull(index + delta)?.requestFocus()
            }
            !horizontal -> {
                val next = actions.indexOfFirst { current in it } + delta
                if (next < 0) close.requestFocus()
                else actions.getOrNull(next)?.first()?.requestFocus()
            }
            current == power -> if (delta < 0) backToDevices()
            current in swatches -> {
                val next = swatches.indexOf(current) + delta
                if (next < 0) backToDevices() else swatches.getOrNull(next)?.requestFocus()
            }
            else -> adjust(current, delta, event.repeatCount)
        }
        return true
    }

    private fun adjust(current: View?, delta: Int, repeat: Int) {
        if (sending) return
        val step = if (repeat >= 6) delta * 5 else delta
        when (current) {
            brightness -> level = (level + step).coerceIn(1, 100)
            temperature -> kelvin = (kelvin + step * 50).coerceIn(2000, 6500)
            hue -> {
                degrees = (degrees + step + 360) % 360
                if (percent == 0) percent = 100
            }
            saturation -> percent = (percent + step).coerceIn(0, 100)
            else -> return
        }
        drawPreview()
    }

    private fun previewColor(): String {
        val rgb = Color.HSVToColor(floatArrayOf(degrees.toFloat(), percent / 100f, 1f))
        return String.format(Locale.US, "#%06X", rgb and 0xffffff)
    }

    private fun drawPreview() {
        brightness.text = "Яркость     ‹   $level %   ›"
        temperature.text = "Белый свет     ‹   $kelvin К   ›"
        val rgb = previewColor()
        hue.text = "Оттенок     ‹   $degrees°   ›      $rgb"
        hue.setCompoundDrawables(dot(rgb, 21), null, null, null)
        saturation.text = "Насыщенность     ‹   $percent %   ›"
    }

    private fun showDevice(device: ZigbeeTvDevice?, reset: Boolean = true) {
        selected = device
        rows.forEach { (id, row) -> row.isSelected = id == device?.ieee }
        power.visibility = if (device?.canSwitch == true) VISIBLE else GONE
        brightness.visibility = if (device?.canDim == true) VISIBLE else GONE
        palette.visibility = if (device?.canSetRgb == true) VISIBLE else GONE
        hue.visibility = palette.visibility
        saturation.visibility = palette.visibility
        temperature.visibility = if (device?.canSetWhite == true) VISIBLE else GONE
        if (device == null) {
            title.text = "Устройства Zigbee"
            state.maxLines = 4
            return
        }
        title.text = device.name
        power.text = when (device.on) {
            true -> "Выключить"
            false -> "Включить"
            null -> "Переключить"
        }
        state.maxLines = if (device.canSetRgb) 2 else 8
        state.text = listOf(device.summary(), device.model, device.readings)
            .filter { it.isNotBlank() }.joinToString("   ·   ")
        swatches.forEachIndexed { i, swatch ->
            swatch.isSelected = colors.keys.elementAt(i) == device.activeColor
        }
        // Keep local edits while polling, discard them on a device change or after an answer.
        if (reset || !brightness.hasFocus()) level = (device.brightness ?: 100).coerceIn(1, 100)
        if (reset || !temperature.hasFocus()) kelvin = device.colorTemp?.let { ZigbeeTvDevice.kelvin(it) } ?: 4000
        if (reset || (!hue.hasFocus() && !saturation.hasFocus())) {
            val hsv = FloatArray(3)
            Color.colorToHSV(Color.parseColor(device.color ?: "#FF0000"), hsv)
            degrees = hsv[0].roundToInt() % 360
            percent = (hsv[1] * 100).roundToInt()
        }
        drawPreview()
    }

    private fun ZigbeeTvDevice.summary(): String {
        if (!online) return "Нет связи"
        return listOfNotNull(
            on?.let { if (it) "Вкл" else "Выкл" },
            brightness?.takeIf { on != false }?.let { "$it %" },
            activeColor,
            activeTemperature?.let { "${ZigbeeTvDevice.kelvin(it)} К" }
        ).joinToString("   ·   ").ifEmpty { "В сети" }
    }

    private fun applyStatus(status: JSONObject, reset: Boolean) {
        val ready = status.optBoolean("ready")
        val array = status.getJSONArray("devices")
        devices = (0 until array.length()).mapNotNull { index ->
            array.optJSONObject(index)?.let { parseDevice(it, ready) }
        }
            .filter { it.ieee.isNotBlank() }.distinctBy { it.ieee }
            .sortedWith(compareBy({ it.name.lowercase() }, { it.ieee }))
        network.text = when {
            !status.optBoolean("hardwarePresent", ready) -> "Модуль Zigbee не найден"
            !ready -> "Модуль Zigbee недоступен"
            else -> "Zigbee    ·    В сети ${devices.count { it.online }} из ${devices.size}"
        }
        val focused = findFocus()
        val previousId = selected?.ieee
        val current = devices.firstOrNull { it.ieee == previousId } ?: devices.firstOrNull()
        val rebuild = rows.keys.toList() != devices.map { it.ieee }
        val restore = (rebuild && list.hasFocus()) || (panel.hasFocus() && current?.ieee != previousId)
        if (rebuild) {
            rows.clear()
            list.removeAllViews()
            devices.forEach { device ->
                val id = device.ieee
                val row = button("") {
                    rows[id]?.requestFocus()
                    if (selected?.ieee != id) showDevice(devices.firstOrNull { it.ieee == id })
                    controls.firstOrNull { it.first().isShown }?.first()?.requestFocus()
                }.apply {
                    gravity = Gravity.CENTER_VERTICAL
                    maxLines = 2
                    setOnFocusChangeListener { _, hasFocus ->
                        if (hasFocus) showDevice(devices.firstOrNull { it.ieee == id })
                        hint()
                    }
                }
                rows[id] = row
                list.addView(row, RowParams(-1, dp(59)).apply { bottomMargin = dp(7) })
            }
        }
        devices.forEach { d ->
            val row = rows.getValue(d.ieee)
            val text = "${d.name.take(28)}\n${d.summary()}"
            if (row.text.toString() != text) row.text = text
        }
        showDevice(current, reset || previousId != current?.ieee)
        if (current == null) {
            state.text = when {
                !ready -> "Проверьте доступность Zigbee в веб-панели станции."
                else -> "Пока нет устройств. Добавьте их в разделе «Умный дом» веб-панели станции."
            }
        }
        when {
            restore || focused?.isShown == false -> (rows[current?.ieee] ?: refresh).requestFocus()
            previousId == null && current != null && focused == refresh -> focusFirst()
        }
        hint()
    }

    private fun hint() {
        if (sending) return
        val focused = findFocus()
        message.text = when {
            focused in swatches -> "${focused?.contentDescription}    ·    ← →  Выбрать цвет    ·    OK  Применить    ·    Назад  К устройствам"
            focused == power -> "OK  ${power.text}    ·    Назад  К устройствам"
            panel.hasFocus() -> "← →  Изменить    ·    OK  Применить    ·    Назад  К устройствам"
            list.hasFocus() && controls.any { it.first().isShown } -> "↑ ↓  Выбрать устройство    ·    OK  Управление    ·    Назад  Закрыть"
            else -> "Данные обновляются автоматически    ·    Назад  Закрыть"
        }
    }

    private fun send(command: String, value: Int? = null, rgb: String? = null) {
        val target = selected ?: return
        if (sending || !target.allows(command)) return
        val body = JSONObject().put("ieee", target.ieee).put("command", command)
        if (value != null) body.put("value", value)
        if (rgb != null) body.put("rgb", rgb)
        message.text = "Отправляем команду…"
        request(body)
    }

    // One POST at a time. A user command invalidates any older GET result already in flight.
    private fun request(body: JSONObject? = null) {
        if (sending || (reading && body == null) || !isAttachedToWindow) return
        ui.removeCallbacks(poll)
        reading = body == null
        sending = body != null
        val ticket = ++generation
        thread(isDaemon = true, name = "ZigbeeTV") {
            val result = runCatching { fetch(body) }.getOrNull()
            ui.post {
                if (ticket != generation || !isAttachedToWindow) return@post
                reading = false
                sending = false
                if (result?.optJSONArray("devices") != null) {
                    applyStatus(result, reset = body != null)
                } else {
                    applyStatus(JSONObject("""{"devices":[]}"""), reset = true)
                    network.text = "Нет связи со станцией"
                    state.text = "Проверьте подключение и нажмите «Обновить»."
                }
                if (body != null && result?.optBoolean("ok") != true) {
                    message.text = "Не удалось подтвердить команду. Проверьте состояние устройства."
                }
                ui.postDelayed(poll, 5000L)
            }
        }
    }

    private fun fetch(body: JSONObject?): JSONObject {
        val path = if (body == null) "status" else "device/control"
        val conn = URL("http://127.0.0.1:8080/api/zigbee/$path").openConnection() as HttpURLConnection
        try {
            conn.instanceFollowRedirects = false
            conn.connectTimeout = 1000
            conn.readTimeout = 3000
            if (body != null) {
                val bytes = body.toString().toByteArray()
                conn.requestMethod = "POST"
                conn.doOutput = true
                conn.setFixedLengthStreamingMode(bytes.size)
                conn.setRequestProperty("Content-Type", "application/json")
                conn.outputStream.use { it.write(bytes) }
            }
            val stream = if (conn.responseCode in 200..299) conn.inputStream else conn.errorStream
            return JSONObject(stream.bufferedReader().use { it.readText() })
        } finally {
            conn.disconnect()
        }
    }

    private fun parseDevice(d: JSONObject, ready: Boolean): ZigbeeTvDevice {
        val id = d.optString("ieee")
        val s = d.optJSONObject("state") ?: JSONObject()
        val readings = buildList {
            fun number(key: String, unit: String) {
                (s.opt(key) as? Number)?.let { add("$it $unit") }
            }
            number("temperature", "°C")
            number("humidity", "%")
            number("illuminance", "лк")
            number("power", "Вт")
            number("voltage", "В")
            (s.opt("targetTemperature") as? Number)?.let { add("Цель $it °C") }
            (s.opt("contact") as? Boolean)?.let { add(if (it) "Закрыто" else "Открыто") }
            (s.opt("occupancy") as? Boolean)?.let { add(if (it) "Движение" else "Нет движения") }
            (s.opt("alarm") as? Boolean)?.let { add(if (it) "Тревога" else "Норма") }
            (s.opt("battery") as? Number)?.let { add("Батарея $it %") }
        }
        return ZigbeeTvDevice(
            ieee = id, name = d.optString("name").trim().ifEmpty { id },
            model = d.optString("model"), category = d.optString("category"),
            online = ready && d.optBoolean("online"), on = s.opt("on") as? Boolean,
            brightness = (s.opt("brightness") as? Number)?.toInt()?.takeIf { it in 0..100 },
            supportsBrightness = d.optBoolean("supportsBrightness", s.opt("brightness") is Number),
            supportsColor = d.optBoolean("supportsColor"),
            supportsColorTemp = d.optBoolean("supportsColorTemp"),
            color = s.optString("color").uppercase().takeIf { it.matches(Regex("#[0-9A-F]{6}")) },
            colorTemp = s.optInt("colorTemp").takeIf { it in 153..500 },
            colorMode = s.optString("colorMode"), readings = readings.joinToString("   ·   ")
        )
    }

    private fun dp(value: Int) = (value * resources.displayMetrics.density).roundToInt()
    private fun column() = LinearLayout(context).apply { orientation = LinearLayout.VERTICAL }

    private fun label(text: String, size: Int, bold: Boolean = false) = TextView(context).apply {
        this.text = text
        textSize = size.toFloat()
        maxLines = 1
        ellipsize = TextUtils.TruncateAt.END
        gravity = Gravity.CENTER_VERTICAL
        setTextColor(Color.parseColor(if (bold) "#F8FAFC" else "#C6D7EC"))
        if (bold) typeface = Typeface.DEFAULT_BOLD
    }

    private fun button(text: String, action: () -> Unit) = label(text, 14, true).apply {
        gravity = Gravity.CENTER
        setPadding(dp(13), 0, dp(13), 0)
        isFocusable = true
        setOnClickListener { action() }
        setOnFocusChangeListener { _, _ -> hint() }
        LiquidGlassKit.applyGlass(this, radiusDp = 13f, baseTint = Color.parseColor("#47152A43"),
            focusTint = Color.parseColor("#D32C6398"), focusStroke = Color.WHITE)
    }

    private fun dot(color: String, size: Int) = GradientDrawable().apply {
        shape = GradientDrawable.OVAL
        setColor(Color.parseColor(color))
        setStroke(dp(1), Color.parseColor("#60FFFFFF"))
        setBounds(0, 0, dp(size), dp(size))
    }
}
