// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.simulator

import dev.perinkpheral.core.Json
import java.io.IOException
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URI
import java.net.http.HttpClient
import java.net.http.HttpConnectTimeoutException
import java.net.http.HttpRequest
import java.net.http.HttpResponse
import java.net.http.HttpTimeoutException
import java.time.Duration
import java.util.Base64
import javax.net.ssl.SSLHandshakeException

/**
 * The simulator's network, in the process that started it (the command line or the IDE). The
 * simulator connects to this port (`--fetcher-port`), sends one request per line and gets one
 * answer per line. The system may deny local-network access to programs an IDE starts, while
 * the IDE itself is allowed and a user's own server lives there.
 *
 * One request is one exchange: a redirect is the answer, with its target resolved, and the
 * simulator decides whether to follow it by the firmware's host and header rules, which are
 * C and are not duplicated here.
 *
 * Request:  {"method", "url", "headers": {name: value}, "body": base64, "max": bytes,
 *            "timeout": seconds, "trust": [files of certificate authorities the application
 *            trusts beside the computer's own], "headerEvents": optional boolean}
 * With headerEvents, a flushed {"event":"headers"} line precedes the completed answer.
 * The simulator captures its own clocks at that event, independently of body duration.
 * Answer:   {"status": HTTP status, or a HOST_FAILED_* code, "headers": {name: [values]}, "headers_overflow": boolean,
 *            "metadata": {name: firstValue}, "body": base64, "next": the absolute address a redirect leads to}
 */
object SimulatorNetwork {
    // sdk/host_api.h values
    private const val NO_ANSWER = -2L
    private const val TIMEOUT = -5L
    private const val NOT_TRUSTED = -6L
    private const val TOO_LARGE = -7L
    private const val RESPONSE_HEADERS_BYTES = 1024
    private const val RESPONSE_HEADER_NAME_MAX = 63
    private const val WAITING_CONNECTIONS = 128
    private const val USER_AGENT = "perinkpheral" // what the device sends unless the application gives its own
    private val REDIRECTS = setOf(301, 302, 303, 307, 308)
    private val KEPT_HEADERS = setOf(
        "content-type",
        "content-length",
        "etag",
        "last-modified",
        "location",
        "link",
        "retry-after",
    )

    // Set by the HTTP client itself; it refuses them from the caller.
    private val CLIENTS_OWN = setOf("host", "connection", "content-length", "expect", "upgrade")

    private val client: HttpClient by lazy { clientTrusting(emptyList()) }

    /** Clients by authority set: the one used last is kept for the next request. */
    private val trustingClients = java.util.concurrent.ConcurrentHashMap<List<String>, HttpClient>()

    private fun clientTrusting(files: List<String>): HttpClient {
        val builder = HttpClient.newBuilder().followRedirects(HttpClient.Redirect.NEVER)
            .version(HttpClient.Version.HTTP_1_1).connectTimeout(Duration.ofSeconds(15))
        if (files.isNotEmpty()) builder.sslContext(contextTrusting(files))
        return builder.build()
    }

    /** The computer's own authorities and, beside them, the application's. */
    private fun contextTrusting(files: List<String>): javax.net.ssl.SSLContext {
        val own = java.security.KeyStore.getInstance(java.security.KeyStore.getDefaultType()).apply { load(null) }
        files.forEachIndexed { index, file ->
            own.setCertificateEntry(
                "app-$index",
                dev.perinkpheral.core.build.Certificates.read(java.io.File(file), Long.MAX_VALUE),
            )
        }
        fun managerOf(store: java.security.KeyStore?): javax.net.ssl.X509TrustManager {
            val managers = javax.net.ssl.TrustManagerFactory.getInstance(
                javax.net.ssl.TrustManagerFactory.getDefaultAlgorithm(),
            )
            managers.init(store)
            return managers.trustManagers.filterIsInstance<javax.net.ssl.X509TrustManager>().first()
        }
        val computers = managerOf(null)
        val applications = managerOf(own)
        val both = object : javax.net.ssl.X509TrustManager {
            override fun checkClientTrusted(chain: Array<java.security.cert.X509Certificate>, type: String) =
                computers.checkClientTrusted(chain, type)

            override fun checkServerTrusted(chain: Array<java.security.cert.X509Certificate>, type: String) {
                try {
                    computers.checkServerTrusted(chain, type)
                } catch (error: java.security.cert.CertificateException) {
                    applications.checkServerTrusted(chain, type)
                }
            }

            override fun getAcceptedIssuers() = computers.acceptedIssuers + applications.acceptedIssuers
        }
        return javax.net.ssl.SSLContext.getInstance("TLS").apply { init(null, arrayOf(both), null) }
    }

    private var server: ServerSocket? = null

    /** The port the simulator connects to; the server starts on first use. */
    @Synchronized
    fun port(): Int {
        server?.let { return it.localPort }
        // Backlog for every simulator of a parallel run to connect at once: a connection finding the
        // queue full is retried a second later, which a scenario's wait may not allow.
        val socket = ServerSocket(0, WAITING_CONNECTIONS, InetAddress.getLoopbackAddress())
        server = socket
        val thread = Thread({
            while (!socket.isClosed) {
                val connection = try {
                    socket.accept()
                } catch (error: IOException) {
                    break
                }
                Thread({ serve(connection) }, "perINKpheral simulator request").apply { isDaemon = true }.start()
            }
        }, "perINKpheral simulator network")
        thread.isDaemon = true
        thread.start()
        return socket.localPort
    }

    private fun serve(connection: Socket) {
        connection.use {
            val reader = it.getInputStream().bufferedReader()
            val writer = it.getOutputStream().bufferedWriter()
            while (true) {
                val line = reader.readLine() ?: break
                val answer = try {
                    fetch(Json.parse(line) as Map<*, *>) {
                        writer.write("{\"event\":\"headers\"}\n")
                        writer.flush()
                    }
                } catch (error: Exception) {
                    // Every request gets an answer, whatever failed; the failure is logged.
                    System.err.println("simulator network: ${error.javaClass.simpleName}: ${error.message}")
                    mapOf("status" to NO_ANSWER)
                }
                writer.write(Json.write(answer))
                writer.write("\n")
                writer.flush()
            }
        }
    }

    private val JSON_SUFFIX = Regex("[a-z0-9!#$%&'*+.^_`|~-]+/[a-z0-9!#$%&'*+.^_`|~-]+\\+json")
    private val XML_SUFFIX = Regex("[a-z0-9!#$%&'*+.^_`|~-]+/[a-z0-9!#$%&'*+.^_`|~-]+\\+xml")

    private fun fetch(asked: Map<*, *>, headersReceived: () -> Unit): Map<String, Any?> {
        val method = asked["method"] as String
        val url = URI.create(asked["url"] as String)
        val body = Base64.getDecoder().decode((asked["body"] as? String).orEmpty())
        val headers = (asked["headers"] as? Map<*, *>).orEmpty()
        val configuredMax = (asked["max"] as? Long) ?: (256L * 1024)
        val timeout = Duration.ofSeconds((asked["timeout"] as? Long) ?: 15L)
        val wantsValues = asked["values"] == true
        val trust = (asked["trust"] as? List<*>).orEmpty().map { it as String }
        try {
            val request = HttpRequest.newBuilder(url).timeout(timeout)
                .method(
                    method,
                    if (body.isEmpty()) {
                        HttpRequest.BodyPublishers.noBody()
                    } else {
                        HttpRequest.BodyPublishers.ofByteArray(body)
                    },
                )
            var hasAgent = false
            for ((name, value) in headers) {
                name as String
                if (name.lowercase() in CLIENTS_OWN) continue
                hasAgent = hasAgent || name.equals("User-Agent", ignoreCase = true)
                request.header(name, value as String)
            }
            if (!hasAgent) request.header("User-Agent", USER_AGENT)
            // Keyed by file modification time: a certificate changed while the IDE runs is reloaded.
            val key = trust.map { it + "@" + java.io.File(it).lastModified() }
            val chosen = try {
                if (trust.isEmpty()) {
                    client
                } else {
                    // Another set (another application or a changed certificate) releases the previous client.
                    if (!trustingClients.containsKey(key)) trustingClients.clear()
                    trustingClients.getOrPut(key) { clientTrusting(trust) }
                }
            } catch (error: Exception) {
                // The application's certificates could not be read: nothing it requests is trusted.
                System.err.println("simulator network: the application's certificates: ${error.message}")
                return mapOf("status" to NOT_TRUSTED)
            }
            val response = chosen.send(request.build(), HttpResponse.BodyHandlers.ofInputStream())
            // The timeout bounds the request up to its headers; the body gets the same time again, and a
            // server sending a byte now and then is cut off when it expires, as on the device.
            val headersReceivedNs = System.nanoTime()
            if (asked["headerEvents"] == true) headersReceived()
            val stream = response.body()
            val isCut = java.util.concurrent.atomic.AtomicBoolean(false)
            val deadline = java.util.Timer(true)
            deadline.schedule(
                object : java.util.TimerTask() {
                    override fun run() {
                        isCut.set(true)
                        runCatching { stream.close() }
                    }
                },
                timeout.toMillis(),
            )
            // A non-2xx response whose values are picked keeps its status however its page arrives, as on
            // the device; its body then yields nothing. Picked polls keep their JSON projection limit even
            // when the refusal has a non-JSON Content-Type. Other responses use the streamed transport limit.
            val mimeTypes = response.headers().allValues("content-type").map {
                it.substringBefore(';').trim(' ', '\t').lowercase()
            }
            fun format(type: String) = when {
                type == "application/json" || type == "text/json" || JSON_SUFFIX.matches(type) -> 1
                type == "application/xml" || type == "text/xml" || XML_SUFFIX.matches(type) -> 2
                else -> 0
            }
            val mime = mimeTypes.map(::format).distinct().singleOrNull() ?: 0
            val picked = wantsValues
            val most = if (picked) configuredMax else (asked["rawMax"] as? Long) ?: configuredMax
            val isRefusal = picked && response.statusCode() !in 200..299
            val kept = LinkedHashMap<String, Any?>()
            var headerBytes = 0
            var headersOverflow = false
            for ((name, values) in response.headers().map()) {
                val accepted = ArrayList<String>()
                for (value in values) {
                    val bytes = name.length + value.toByteArray(Charsets.UTF_8).size + 2
                    if (headersOverflow || name.length > RESPONSE_HEADER_NAME_MAX ||
                        headerBytes + bytes > RESPONSE_HEADERS_BYTES
                    ) {
                        headersOverflow = true
                        break
                    }
                    accepted += value
                    headerBytes += bytes
                }
                if (accepted.isNotEmpty()) kept[name.lowercase()] = accepted
            }
            val metadata = response.headers().map().filterKeys { it.lowercase() in KEPT_HEADERS }
                .mapValues { it.value.firstOrNull().orEmpty() }
            val answer = linkedMapOf<String, Any?>(
                "status" to response.statusCode().toLong(),
                "httpStatus" to response.statusCode().toLong(),
                "headers" to kept,
                "headers_overflow" to headersOverflow,
                "mimeFormat" to mime,
                "metadata" to metadata,
            )
            var content = try {
                stream.use { it.readNBytes((most + 1).toInt()) }
            } catch (error: IOException) {
                if (!isRefusal && isCut.get()) return answer.apply { put("status", TIMEOUT) }
                if (!isRefusal) return answer.apply { put("status", NO_ANSWER) }
                ByteArray(0)
            } finally {
                deadline.cancel()
                answer["bodyElapsedMs"] = (System.nanoTime() - headersReceivedNs) / 1_000_000
            }
            if (isCut.get() || content.size > most) {
                if (!isRefusal) return answer.apply { put("status", if (isCut.get()) TIMEOUT else TOO_LARGE) }
                content = ByteArray(0)
            }
            answer["body"] = Base64.getEncoder().encodeToString(content)
            val location = response.headers().firstValue("location").orElse(null)
            if (response.statusCode() in REDIRECTS && location != null) {
                try {
                    answer["next"] = url.resolve(location).toString()
                } catch (error: IllegalArgumentException) {
                    // A Location that is not an address: the redirect is the answer.
                }
            }
            return answer
        } catch (error: HttpConnectTimeoutException) {
            return mapOf("status" to TIMEOUT)
        } catch (error: HttpTimeoutException) {
            return mapOf("status" to TIMEOUT)
        } catch (error: SSLHandshakeException) {
            return mapOf("status" to NOT_TRUSTED)
        } catch (error: IOException) {
            return mapOf("status" to if (error.cause is SSLHandshakeException) NOT_TRUSTED else NO_ANSWER)
        } catch (error: IllegalArgumentException) {
            return mapOf("status" to NO_ANSWER)
        }
    }
}
