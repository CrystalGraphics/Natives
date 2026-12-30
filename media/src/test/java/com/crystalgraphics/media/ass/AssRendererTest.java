package com.crystalgraphics.media.ass;

import org.junit.Assume;
import org.junit.Test;

import java.io.IOException;
import java.io.UncheckedIOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.Arrays;
import java.util.Random;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class AssRendererTest {

    /** A drawing: a red square of 40 by 40 at 10, 20. libass still wants a font before it draws one. */
    private static final String SCRIPT = "[Script Info]\nScriptType: v4.00+\nPlayResX: 160\nPlayResY: 120\n\n"
            + "[V4+ Styles]\nFormat: Name, PrimaryColour, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV\n"
            + "Style: Default,&H000000FF,1,0,0,7,0,0,0\n\n"
            + "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
            + "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,{\\an7\\pos(10,20)\\p1}m 0 0 l 40 0 40 40 0 40\n";

    private final int[] boxes = new int[AssRenderer.BOXES];
    private final ByteBuffer out = ByteBuffer.allocateDirect(320 * 240 * 4);

    /** RRGGBBAA at a point of the frame; 0 outside every rectangle. */
    private int pixel(int x, int y) {
        int at = 0;
        for (int b = 0; b < boxes[0]; b++) {
            int left = boxes[1 + 4 * b], top = boxes[2 + 4 * b], width = boxes[3 + 4 * b], height = boxes[4 + 4 * b];
            if (x >= left && y >= top && x < left + width && y < top + height) {
                return out.getInt(at + ((y - top) * width + x - left) * 4);
            }
            at += width * height * 4;
        }
        return 0;
    }

    /** The lowest row of a 160 by 120 frame with anything on it. */
    private int lowest() {
        for (int y = 119; y > 0; y--) {
            for (int x = 0; x < 160; x++) if ((pixel(x, y) & 0xFF) != 0) return y;
        }
        return 0;
    }

    /** A font file and its family: the only fonts there are where libass has no system provider, as on Linux. */
    private static final String[][] FONTS = {
            {"C:/Windows/Fonts/arial.ttf", "Arial"},
            {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "DejaVu Sans"},
            {"/System/Library/Fonts/Supplemental/Arial.ttf", "Arial"}};

    private static AssRenderer renderer() {
        for (String[] font : FONTS) {
            if (!Files.exists(Paths.get(font[0]))) continue;
            AssRenderer ass = new AssRenderer(font[1]);
            try {
                ass.addFont(font[0], Files.readAllBytes(Paths.get(font[0])));
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
            return ass;
        }
        Assume.assumeTrue("no known font here", false);
        return null;
    }

    @Test
    public void aScriptIsDrawnPremultipliedAndOnlyWhenItChanges() {
        try (AssRenderer ass = renderer()) {
            assertTrue(ass.script(SCRIPT.getBytes(StandardCharsets.UTF_8)));
            assertTrue(ass.render(1500, 160, 120, boxes, out) > 0);
            // The rectangle is libass's bitmaps', which are padded: it holds the square
            assertEquals(1, boxes[0]);
            assertTrue(boxes[1] <= 10 && boxes[2] <= 20 && boxes[1] + boxes[3] >= 50 && boxes[2] + boxes[4] >= 60);
            assertTrue(boxes[3] < 64 && boxes[4] < 64);
            assertEquals(0xFF0000FF, pixel(30, 40));
            assertEquals(0, pixel(boxes[1] + boxes[3] - 1, boxes[2]) & 0xFF);
            assertEquals(0, ass.render(1600, 160, 120, boxes, out));
            assertTrue(ass.render(3000, 160, 120, boxes, out) > 0);
            assertEquals(0, boxes[0]);
        }
    }

    @Test
    public void aLargerFrameDrawsTheSameLayoutLarger() {
        try (AssRenderer ass = renderer()) {
            ass.script(SCRIPT.getBytes(StandardCharsets.UTF_8));
            ass.videoSize(160, 120);
            assertTrue(ass.render(1500, 320, 240, boxes, out) > 0);
            assertEquals(0xFF0000FF, pixel(21, 41));
            assertEquals(0xFF0000FF, pixel(98, 118));
            assertEquals(0, pixel(102, 80) & 0xFF);
        }
    }

    @Test
    public void aLinePositionMovesBottomLinesAndNotPlacedOnes() {
        try (AssRenderer ass = renderer()) {
            // A line of text at the bottom (alignment 2), and the square placed at 10, 20
            String script = SCRIPT.replace("1,0,0,7,0,0,0", "1,0,0,2,0,0,0")
                    + "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,HELLO\n";
            assertTrue(ass.script(script.getBytes(StandardCharsets.UTF_8)));
            assertTrue(ass.render(1500, 160, 120, boxes, out) > 0);
            int before = lowest();
            assertEquals(0xFF0000FF, pixel(30, 40));

            ass.linePosition(25);
            assertTrue(ass.render(1500, 160, 120, boxes, out) > 0);
            // A quarter of the 120 rows up, while the placed square stays
            assertTrue(before + " to " + lowest(), before - lowest() >= 25 && before - lowest() <= 35);
            assertEquals(0xFF0000FF, pixel(30, 40));

            ass.linePosition(25);
            assertEquals(0, ass.render(1500, 160, 120, boxes, out));
        }
    }

    @Test
    public void linesFarApartAreDrawnInRectanglesThatDoNotOverlap() {
        try (AssRenderer ass = renderer()) {
            ass.header(SCRIPT.substring(0, SCRIPT.indexOf("Dialogue")).getBytes(StandardCharsets.UTF_8));
            ass.event("0,0,Default,,0,0,0,,{\\an7\\pos(0,0)\\p1}m 0 0 l 10 0 10 10 0 10".getBytes(StandardCharsets.UTF_8), 0, 1000);
            ass.event("1,0,Default,,0,0,0,,{\\an7\\pos(0,100)\\p1}m 0 0 l 10 0 10 10 0 10".getBytes(StandardCharsets.UTF_8), 0, 1000);
            assertTrue(ass.render(500, 160, 120, boxes, out) > 0);
            assertEquals(2, boxes[0]);
            assertEquals(0xFF0000FF, pixel(5, 5));
            assertEquals(0xFF0000FF, pixel(5, 105));
        }
    }

    @Test
    public void aSmallBufferIsToldWhatItNeedsAndThenDrawn() {
        try (AssRenderer ass = renderer()) {
            ass.script(SCRIPT.getBytes(StandardCharsets.UTF_8));
            long needed = -ass.render(1500, 160, 120, boxes, ByteBuffer.allocateDirect(16));
            assertTrue(needed > 16);
            assertEquals(needed, ass.render(1500, 160, 120, boxes, out));
        }
    }

    @Test
    public void aContainersEventsDraw() {
        try (AssRenderer ass = renderer()) {
            ass.header(SCRIPT.substring(0, SCRIPT.indexOf("Dialogue")).getBytes(StandardCharsets.UTF_8));
            byte[] packet = "0,0,Default,,0,0,0,,{\\pos(0,0)\\p1}m 0 0 l 20 0 20 20 0 20".getBytes(StandardCharsets.UTF_8);
            ass.event(packet, 500, 1000);
            ass.event(packet, 500, 1000);
            assertTrue(ass.render(700, 160, 120, boxes, out) > 0);
            assertEquals(0xFF0000FF, pixel(10, 10));
            ass.clear();
            assertTrue(ass.render(700, 160, 120, boxes, out) > 0);
            assertEquals(0, boxes[0]);
        }
    }

    /** Run longer with FFMPEG_FUZZ, as the demuxer's is. A crash takes the JVM with it. */
    @Test
    public void damagedScriptsAndPacketsDoNotCrash() {
        String fuzz = System.getenv("FFMPEG_FUZZ");
        int runs = fuzz == null ? 500 : Integer.parseInt(fuzz);
        byte[] script = SCRIPT.getBytes(StandardCharsets.UTF_8);
        byte[] tags = "0,0,Default,,0,0,0,,{\\t(\\frz360\\fscx400\\bord9\\blur9)\\move(0,0,9,9)\\p1}m 0 0 b 9 9 9 0 0 9"
                .getBytes(StandardCharsets.UTF_8);
        Random random = new Random(1);
        try (AssRenderer ass = renderer()) {
            for (int run = 0; run < runs; run++) {
                ass.script(damaged(script, random));
                ass.event(damaged(tags, random), 0, 5000);
                ass.render(random.nextInt(5000), 160, 120, boxes, out);
            }
        }
    }

    private static byte[] damaged(byte[] from, Random random) {
        byte[] bytes = from.clone();
        for (int n = 1 + random.nextInt(8); n > 0; n--) {
            bytes[random.nextInt(bytes.length)] = (byte) (random.nextBoolean() ? random.nextInt(256) : "0123456789-{}\\(),"
                    .charAt(random.nextInt(17)));
        }
        return random.nextInt(4) == 0 ? Arrays.copyOf(bytes, random.nextInt(bytes.length)) : bytes;
    }

    @Test
    public void junkIsRefused() {
        try (AssRenderer ass = renderer()) {
            assertFalse(ass.script(new byte[] {1, 2, 3}));
        }
    }
}
