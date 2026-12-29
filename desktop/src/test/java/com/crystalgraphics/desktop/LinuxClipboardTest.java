package com.crystalgraphics.desktop;

import org.junit.BeforeClass;
import org.junit.Test;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

/**
 * What another X11 program gets from us and we get from it: a second connection stands for that program, on a selection
 * of the test's own. A round trip through one connection never leaves the library, so it shows none of this.
 */
public class LinuxClipboardTest {

    private static long peer;

    @BeforeClass
    public static void anotherProgram() {
        assumeTrue("linux".equalsIgnoreCase(System.getProperty("os.name")));
        assumeTrue(DesktopClipboard.isAvailable());
        assumeTrue(NativeDesktop.isolate() != null);
        peer = NativeDesktop.testPeer();
        assertNotEquals(0, peer);
    }

    private static byte[] utf(String text) {
        return text.getBytes(StandardCharsets.UTF_8);
    }

    private static void write(String format, byte[] data) {
        assertTrue(DesktopClipboard.write(Collections.singletonMap(format, data)));
    }

    private static void theyWrite(String format, byte[] data) {
        assertTrue(NativeDesktop.testPeerWrite(peer, new String[] {format}, new byte[][] {data}));
    }

    private static List<String> theirTargets() {
        return Arrays.asList(NativeDesktop.testPeerTargets(peer));
    }

    private static byte[] theyRead(String target) {
        return NativeDesktop.testPeerRead(peer, target);
    }

    private static byte[] big(int size) {
        byte[] out = new byte[size];
        for (int i = 0; i < size; i++) out[i] = (byte) (i * 31 + (i >> 8));
        return out;
    }

    @Test
    public void textGoesUnderTheOldNamesToo() {
        write(DesktopClipboard.TEXT, utf("caf\u00e9 \u72FC"));
        assertTrue(theirTargets().containsAll(Arrays.asList("UTF8_STRING", "STRING", "TEXT", "TIMESTAMP", "MULTIPLE")));
        assertArrayEquals(utf("caf\u00e9 \u72FC"), theyRead("UTF8_STRING"));
        assertArrayEquals("caf\u00e9 ?".getBytes(StandardCharsets.ISO_8859_1), theyRead("STRING"));
    }

    @Test
    public void textOfferedOnlyTheOldWayIsRead() {
        theyWrite("STRING", "caf\u00e9".getBytes(StandardCharsets.ISO_8859_1));
        assertEquals(Collections.singletonList(DesktopClipboard.TEXT), DesktopClipboard.formats());
        assertArrayEquals(utf("caf\u00e9"), DesktopClipboard.read(DesktopClipboard.TEXT));
    }

    @Test
    public void filesOfferedOnlyAsAFileManagersListAreRead() {
        theyWrite("x-special/gnome-copied-files", utf("cut\nfile:///tmp/a%20b\nfile:///tmp/c"));
        assertTrue(DesktopClipboard.formats().contains(DesktopClipboard.FILES));
        assertTrue(DesktopClipboard.formats().contains(DesktopClipboard.CUT));
        assertArrayEquals(utf("file:///tmp/a%20b\r\nfile:///tmp/c\r\n"), DesktopClipboard.read(DesktopClipboard.FILES));
        assertNotNull(DesktopClipboard.read(DesktopClipboard.CUT));
    }

    @Test
    public void aPictureGoesAndComesAsABmpWithItsAlpha() {
        byte[] picture = {2, 0, 0, 0, 2, 0, 0, 0,
                10, 20, 30, -1, 40, 50, 60, 127,
                70, 80, 90, 0, 1, 2, 3, -1};
        write(DesktopClipboard.BITMAP, picture);
        assertTrue(theirTargets().contains("image/bmp"));
        byte[] bmp = theyRead("image/bmp");
        assertEquals('B', bmp[0]);
        assertEquals('M', bmp[1]);
        theyWrite("image/bmp", bmp);
        assertTrue(DesktopClipboard.formats().contains(DesktopClipboard.BITMAP));
        assertArrayEquals(picture, DesktopClipboard.read(DesktopClipboard.BITMAP));
    }

    @Test
    public void whatIsTooBigForOneMessageGoesInPieces() {
        byte[] data = big(9 * 1024 * 1024 + 3);
        write("application/x-big", data);
        assertArrayEquals(data, theyRead("application/x-big"));
        theyWrite("application/x-big", data);
        assertArrayEquals(data, DesktopClipboard.read("application/x-big"));
    }

    @Test
    public void theirNewContentIsSeen() {
        Map<String, byte[]> forms = new LinkedHashMap<>();
        forms.put(DesktopClipboard.HTML, utf("<b>ours</b>"));
        assertTrue(DesktopClipboard.write(forms));
        long before = DesktopClipboard.sequence();
        theyWrite("image/png", new byte[] {1});
        assertEquals(Collections.singletonList(DesktopClipboard.PNG), DesktopClipboard.formats());
        assertNotEquals(before, DesktopClipboard.sequence());
    }

    @Test
    public void aHungOwnerHoldsNobodyUpTwice() throws InterruptedException {
        theyWrite("UTF8_STRING", utf("held"));
        assertEquals(Collections.singletonList(DesktopClipboard.TEXT), DesktopClipboard.formats());
        NativeDesktop.testPeerHang(peer, 2000);
        long start = System.nanoTime();
        assertEquals(Collections.singletonList(DesktopClipboard.TEXT), DesktopClipboard.formats());
        assertTrue("formats() waited", System.nanoTime() - start < 100_000_000L);
        assertNull(DesktopClipboard.read(DesktopClipboard.TEXT));
        assertTrue("read() waited " + (System.nanoTime() - start), System.nanoTime() - start < 1_600_000_000L);
        Thread.sleep(1200);
        // The answer it gave up on doesn't pass for the next one
        theyWrite("UTF8_STRING", utf("after"));
        assertArrayEquals(utf("after"), DesktopClipboard.read(DesktopClipboard.TEXT));
    }
}
