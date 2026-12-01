// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.simulator

import java.util.concurrent.ExecutionException
import java.util.concurrent.Executors
import java.util.concurrent.Future
import java.util.concurrent.locks.ReentrantReadWriteLock

/** Work run several items at a time and reported in the order given, so output and run
 * comparisons do not depend on completion order. */
object InOrder {
    /**
     * Runs `work` for every item on at most `workers` threads and calls `report` for each, on the
     * caller's thread, in item order, as soon as the item and all before it are done. A throwing
     * item is reported with its exception and stops no other. An item that `isAlone` runs while no
     * other does. One worker is a plain loop on the caller's thread.
     */
    fun <T, R> run(
        items: List<T>,
        workers: Int,
        isAlone: (T) -> Boolean = { false },
        work: (T) -> R,
        report: (item: T, result: Result<R>) -> Unit,
    ) {
        require(workers >= 1) { "at least one worker" }
        if (workers == 1 || items.size <= 1) {
            for (item in items) report(item, attempt(item, work))
            return
        }
        // Fair: an item that runs alone waits for those running and is not overtaken indefinitely.
        val alone = ReentrantReadWriteLock(true)
        val pool = Executors.newFixedThreadPool(minOf(workers, items.size)) { task ->
            Thread(task, "perINKpheral worker").apply { isDaemon = true }
        }
        try {
            val results: List<Future<Result<R>>> = items.map { item ->
                pool.submit<Result<R>> {
                    val lock = if (isAlone(item)) alone.writeLock() else alone.readLock()
                    lock.lock()
                    try {
                        attempt(item, work)
                    } finally {
                        lock.unlock()
                    }
                }
            }
            for ((index, result) in results.withIndex()) {
                val got = try {
                    result.get()
                } catch (error: ExecutionException) {
                    // Not an Exception of the work: out of memory or a broken build of the tools.
                    throw error.cause ?: error
                }
                report(items[index], got)
            }
        } finally {
            pool.shutdownNow()
        }
    }

    private fun <T, R> attempt(item: T, work: (T) -> R): Result<R> = try {
        Result.success(work(item))
    } catch (error: Exception) {
        Result.failure(error)
    }
}
