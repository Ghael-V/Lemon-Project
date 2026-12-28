// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.ironlemon.ironlemon_emulator.utils

import java.io.InputStream

/**
 * Reads the parts of a native crash report that say where it happened: the signal, the thread
 * and its call stack. Android keeps the report as a protobuf (tombstone.proto in AOSP); only the
 * few fields used here are decoded.
 */
object NativeCrashReport {
    private const val MAX_BYTES = 8 * 1024 * 1024
    private const val MAX_FRAMES = 48

    /** The report as text lines, or an empty list if it can't be read. */
    fun read(stream: InputStream): List<String> = try {
        val bytes = stream.use { it.readUpTo(MAX_BYTES) }
        describe(Message(bytes, 0, bytes.size))
    } catch (e: Exception) {
        emptyList()
    }

    private fun describe(tombstone: Message): List<String> {
        val lines = mutableListOf<String>()
        val crashedThread = tombstone.number(6)
        tombstone.message(10)?.let { signal ->
            var line = "Signal ${signal.text(2)} (${signal.number(1)})," +
                " code ${signal.text(4)} (${signal.number(3)})"
            if (signal.number(8) != 0L) {
                line += ", fault address 0x${signal.number(9).toULong().toString(16)}"
            }
            lines += line
        }
        tombstone.text(14).takeIf { it.isNotEmpty() }?.let { lines += "Abort message: $it" }
        tombstone.messages(15).forEach { cause ->
            cause.text(1).takeIf { it.isNotEmpty() }?.let { lines += "Cause: $it" }
        }
        val thread = tombstone.messages(16).firstOrNull { it.number(1) == crashedThread }
            ?.message(2) ?: return lines
        lines += "Thread: ${thread.text(2)}"
        thread.messages(4).take(MAX_FRAMES).forEachIndexed { index, frame ->
            val file = frame.text(6).substringAfterLast('/')
            val function = frame.text(4)
            val symbol = if (function.isEmpty()) "" else " ($function+${frame.number(5)})"
            val buildId = frame.text(8)
            val id = if (buildId.isEmpty()) "" else " [${buildId.take(12)}]"
            val pc = frame.number(1).toULong().toString(16).padStart(8, '0')
            lines += "#${index.toString().padStart(2, '0')} pc $pc $file$symbol$id"
        }
        return lines
    }

    private fun InputStream.readUpTo(limit: Int): ByteArray {
        val output = java.io.ByteArrayOutputStream()
        val chunk = ByteArray(64 * 1024)
        while (output.size() < limit) {
            val count = read(chunk, 0, minOf(chunk.size, limit - output.size()))
            if (count < 0) {
                break
            }
            output.write(chunk, 0, count)
        }
        return output.toByteArray()
    }

    /** One protobuf message: its fields by number, in order. */
    private class Message(private val data: ByteArray, start: Int, private val end: Int) {
        private class Field(val number: Int, val value: Long, val start: Int, val end: Int)

        private val fields = mutableListOf<Field>()
        private var position = start

        init {
            while (position < end) {
                val tag = varint()
                val number = (tag ushr 3).toInt()
                when ((tag and 7).toInt()) {
                    0 -> fields += Field(number, varint(), 0, 0)
                    1 -> position += 8
                    2 -> {
                        val length = varint()
                        require(length in 0..(end - position).toLong())
                        fields += Field(number, 0, position, position + length.toInt())
                        position += length.toInt()
                    }
                    5 -> position += 4
                    else -> throw IllegalArgumentException("wire type")
                }
            }
        }

        private fun varint(): Long {
            var result = 0L
            var shift = 0
            while (shift < 64) {
                require(position < end)
                val byte = data[position++].toInt()
                result = result or ((byte and 0x7F).toLong() shl shift)
                if (byte and 0x80 == 0) {
                    return result
                }
                shift += 7
            }
            throw IllegalArgumentException("varint")
        }

        fun number(field: Int): Long = fields.firstOrNull { it.number == field }?.value ?: 0

        fun text(field: Int): String = fields.firstOrNull { it.number == field }
            ?.let { String(data, it.start, it.end - it.start, Charsets.UTF_8) } ?: ""

        fun message(field: Int): Message? =
            fields.firstOrNull { it.number == field }?.let { Message(data, it.start, it.end) }

        fun messages(field: Int): List<Message> =
            fields.filter { it.number == field }.map { Message(data, it.start, it.end) }
    }
}
