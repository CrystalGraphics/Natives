package com.crystalgraphics.media.jxl;

import org.junit.Test;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.util.Arrays;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

/** The test files are known pixels encoded by libjxl 0.13, lossless but for {@code jxl-lossy}. */
public class JxlDecoderTest {

    @Test
    public void aStillDecodes() throws IOException {
        try (JxlDecoder jxl = open("jxl-rgb")) {
            assertEquals(13, jxl.width());
            assertEquals(11, jxl.height());
            assertEquals(1, jxl.frames());
            assertEquals(1, jxl.loopCount());
            assertEquals(0, jxl.durationMs(0));
            assertFalse(jxl.hasAlpha());
            byte[] pixels = decode(jxl, 0);
            // The last pixel of the first row: red is full along it, and it is opaque
            assertEquals((byte) (12 * 255 / 13), pixels[12 * 4]);
            assertEquals((byte) 255, pixels[12 * 4 + 3]);
        }
    }

    @Test
    public void anAnimationDecodesInOrderAndAtRandom() throws IOException {
        byte[][] inOrder = new byte[4][];
        try (JxlDecoder jxl = open("jxl-anim")) {
            assertEquals(4, jxl.frames());
            assertEquals(3, jxl.loopCount());
            assertTrue(jxl.hasAlpha());
            for (int frame = 0; frame < 4; frame++) {
                assertEquals(100 + 50 * frame, jxl.durationMs(frame));
                inOrder[frame] = decode(jxl, frame);
            }
        }
        assertFalse(Arrays.equals(inOrder[0], inOrder[3]));
        try (JxlDecoder jxl = open("jxl-anim")) {
            for (int frame : new int[]{3, 1, 2, 0, 3, 3}) {
                assertArrayEquals("frame " + frame, inOrder[frame], decode(jxl, frame));
            }
        }
    }

    @Test
    public void whatCannotBeReadSaysSo() throws IOException {
        byte[] whole = file("jxl-rgb");
        refused(new byte[]{(byte) 0xFF, 0x0A, 0, 0}, 1 << 24, 1L << 30);
        refused(Arrays.copyOf(whole, whole.length / 2), 1 << 24, 1L << 30);
        refused(whole, 16, 1L << 30);
        refused(whole, 1 << 24, 1024);
    }

    /** Refused at open, or from the frame. */
    private static void refused(byte[] file, int maxPixels, long maxMemory) {
        try (JxlDecoder jxl = JxlDecoder.open(file, 2, maxPixels, 1000, maxMemory)) {
            decode(jxl, 0);
            fail("read");
        } catch (IOException expected) {
            assertTrue(expected.getMessage(), !expected.getMessage().isEmpty());
        }
    }

    private static JxlDecoder open(String name) throws IOException {
        return JxlDecoder.open(file(name), 2, 1 << 24, 1000, 1L << 30);
    }

    private static byte[] decode(JxlDecoder jxl, int frame) throws IOException {
        ByteBuffer rgba = ByteBuffer.allocateDirect(jxl.width() * jxl.height() * 4);
        jxl.decode(frame, rgba);
        byte[] out = new byte[rgba.capacity()];
        rgba.get(out);
        return out;
    }

    private static byte[] file(String name) throws IOException {
        try (InputStream in = JxlDecoderTest.class.getResourceAsStream("/jxl/" + name + ".jxl")) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            for (int count = in.read(buffer); count != -1; count = in.read(buffer)) out.write(buffer, 0, count);
            return out.toByteArray();
        }
    }
}
