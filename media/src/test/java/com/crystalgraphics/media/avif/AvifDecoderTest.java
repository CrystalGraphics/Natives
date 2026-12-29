package com.crystalgraphics.media.avif;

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

/** The test files are libavif's own, from its tests/data. */
public class AvifDecoderTest {

    @Test
    public void aStillDecodes() throws IOException {
        try (AvifDecoder avif = open("white_1x1.avif")) {
            assertEquals(1, avif.width());
            assertEquals(1, avif.height());
            assertEquals(1, avif.frames());
            assertEquals(1, avif.loopCount());
            assertEquals(0, avif.durationMs(0));
            // A white pixel saved lossily: 253, and opaque
            assertArrayEquals(new byte[]{-3, -3, -3, -1}, decode(avif, 0));
        }
    }

    @Test
    public void anAnimationDecodesInOrderAndAtRandom() throws IOException {
        for (String name : new String[]{"colors-animated-8bpc.avif", "colors-animated-12bpc-keyframes-0-2-3.avif"}) {
            byte[][] inOrder;
            try (AvifDecoder avif = open(name)) {
                assertTrue(name, avif.frames() > 1);
                inOrder = new byte[avif.frames()][];
                for (int frame = 0; frame < avif.frames(); frame++) {
                    assertTrue(name, avif.durationMs(frame) > 0);
                    assertTrue(name, avif.keyframeAt(frame) <= frame);
                    inOrder[frame] = decode(avif, frame);
                }
            }
            assertFalse(name, Arrays.equals(inOrder[0], inOrder[inOrder.length - 1]));
            try (AvifDecoder avif = open(name)) {
                for (int frame = avif.frames() - 1; frame >= 0; frame--) {
                    assertArrayEquals(name + " frame " + frame, inOrder[frame], decode(avif, frame));
                }
            }
        }
    }

    /** Scaling works on a view: the decoder's planes stay good for the frames after. */
    @Test
    public void aSmallerDecodeLeavesTheNextFramesRight() throws IOException {
        for (String name : new String[]{"colors-animated-8bpc.avif", "colors-animated-12bpc-keyframes-0-2-3.avif"}) {
            try (AvifDecoder plain = open(name); AvifDecoder scaling = open(name)) {
                int width = scaling.width() / 2, height = scaling.height() / 2;
                ByteBuffer small = ByteBuffer.allocateDirect(width * height * 4);
                for (int frame = 0; frame < scaling.frames(); frame++) {
                    scaling.decode(frame, small, width, height);
                    byte[] whole = decode(plain, frame);
                    int centre = (scaling.height() / 2 * scaling.width() + scaling.width() / 2) * 4;
                    for (int c = 0; c < 4; c++) {
                        assertEquals(name + " frame " + frame, whole[centre + c] & 0xFF,
                                small.get((height / 2 * width + width / 2) * 4 + c) & 0xFF, 12);
                    }
                }
                assertArrayEquals(name, decode(plain, 0), decode(scaling, 0));
            }
        }
    }

    @Test
    public void aBrokenFileFailsByName() throws IOException {
        byte[] file = file("white_1x1.avif");
        for (byte[] broken : new byte[][]{new byte[0], new byte[64], Arrays.copyOf(file, file.length / 2)}) {
            try (AvifDecoder avif = AvifDecoder.open(broken, 1, 1 << 20, 100)) {
                decode(avif, 0);
                fail("decoded " + broken.length + " bytes");
            } catch (IOException expected) {
                assertFalse(expected.getMessage().isEmpty());
            }
        }
    }

    @Test(expected = IOException.class)
    public void aPictureOverTheCapIsRefusedFromItsHeader() throws IOException {
        AvifDecoder.open(file("colors-animated-8bpc.avif"), 1, 16, 100).close();
    }

    private static AvifDecoder open(String name) throws IOException {
        return AvifDecoder.open(file(name), 2, 1 << 24, 1000);
    }

    private static byte[] decode(AvifDecoder avif, int frame) throws IOException {
        ByteBuffer rgba = ByteBuffer.allocateDirect(avif.width() * avif.height() * 4);
        avif.decode(frame, rgba);
        byte[] out = new byte[rgba.capacity()];
        rgba.get(out);
        return out;
    }

    private static byte[] file(String name) throws IOException {
        try (InputStream in = AvifDecoderTest.class.getResourceAsStream("/avif/" + name)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            for (int count = in.read(buffer); count != -1; count = in.read(buffer)) out.write(buffer, 0, count);
            return out.toByteArray();
        }
    }
}
