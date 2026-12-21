package com.openstation.launcher.market

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.os.Handler
import android.os.Looper
import java.util.concurrent.ConcurrentHashMap

class MarketInstallReceiver : BroadcastReceiver() {

    interface Callback {
        fun onPackageInstallerResult(success: Boolean, message: String)
    }

    companion object {
        private const val DEFAULT_TIMEOUT_MS = 120_000L
        private val mainHandler = Handler(Looper.getMainLooper())
        private val sessionCallbacks = ConcurrentHashMap<Int, Pair<Callback, Runnable>>()

        fun registerCallback(sessionId: Int, timeoutMs: Long = DEFAULT_TIMEOUT_MS, callback: Callback) {
            unregisterCallback(sessionId)
            val timeout = Runnable {
                val cb = unregisterCallback(sessionId)
                cb?.onPackageInstallerResult(false, "Превышено время ожидания системного установщика")
            }
            sessionCallbacks[sessionId] = callback to timeout
            mainHandler.postDelayed(timeout, timeoutMs.coerceAtLeast(5_000L))
        }

        fun unregisterCallback(sessionId: Int): Callback? {
            val entry = sessionCallbacks.remove(sessionId) ?: return null
            mainHandler.removeCallbacks(entry.second)
            return entry.first
        }
    }

    override fun onReceive(context: Context, intent: Intent) {
        val sessionId = intent.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -1)
        val status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)
        val rawMsg = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE).orEmpty()

        when (status) {
            PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                @Suppress("DEPRECATION")
                val confirmIntent = intent.getParcelableExtra<Intent>(Intent.EXTRA_INTENT)
                if (confirmIntent != null) {
                    confirmIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    try {
                        context.startActivity(confirmIntent)
                    } catch (e: Throwable) {
                        notifyResult(sessionId, false, "Не удалось открыть системный установщик: ${e.message}")
                    }
                } else {
                    notifyResult(sessionId, false, "Системный установщик не вернул окно подтверждения")
                }
            }
            PackageInstaller.STATUS_SUCCESS -> {
                notifyResult(sessionId, true, "Установка успешно завершена")
            }
            PackageInstaller.STATUS_FAILURE_ABORTED -> {
                notifyResult(sessionId, false, "Установка отменена")
            }
            PackageInstaller.STATUS_FAILURE_BLOCKED -> {
                notifyResult(sessionId, false, "Установка заблокирована системой")
            }
            PackageInstaller.STATUS_FAILURE_CONFLICT -> {
                notifyResult(sessionId, false, "Конфликт подписи или версии с уже установленным приложением")
            }
            PackageInstaller.STATUS_FAILURE_INCOMPATIBLE -> {
                notifyResult(sessionId, false, "APK несовместим с устройством")
            }
            PackageInstaller.STATUS_FAILURE_INVALID -> {
                notifyResult(sessionId, false, "Повреждённый или некорректный APK")
            }
            PackageInstaller.STATUS_FAILURE_STORAGE -> {
                notifyResult(sessionId, false, "Недостаточно памяти для установки")
            }
            else -> {
                val msg = if (rawMsg.isNotEmpty()) "Ошибка установки ($status): $rawMsg" else "Ошибка установки ($status)"
                notifyResult(sessionId, false, msg)
            }
        }
    }

    private fun notifyResult(sessionId: Int, success: Boolean, message: String) {
        val cb = when {
            sessionId >= 0 -> unregisterCallback(sessionId)
            sessionCallbacks.size == 1 -> sessionCallbacks.keys.firstOrNull()?.let { unregisterCallback(it) }
            else -> null
        } ?: return
        mainHandler.post {
            cb.onPackageInstallerResult(success, message)
        }
    }
}
