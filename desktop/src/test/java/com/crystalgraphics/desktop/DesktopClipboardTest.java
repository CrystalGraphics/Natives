package com.crystalgraphics.desktop;

import org.junit.BeforeClass;
import org.junit.Test;

import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.Map;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

/** On a window station of the test's own: nothing here may reach the clipboard of whoever runs it. */
public class DesktopClipboardTest {

    private static String station;

    @BeforeClass
    public static void leaveTheUsersClipboard() {
        assumeTrue(DesktopClipboard.isAvailable());
        station = NativeDesktop.isolate();
        assumeTrue("no window station of our own", station != null);
    }

    private static boolean write(Object... pairs) {
        assertEquals(station, NativeDesktop.station());
        assertFalse("WinSta0".equalsIgnoreCase(NativeDesktop.station()));
        Map<String, byte[]> forms = new LinkedHashMap<>();
        for (int i = 0; i < pairs.length; i += 2) {
            Object value = pairs[i + 1];
            forms.put((String) pairs[i], value instanceof byte[] ? (byte[]) value : utf((String) value));
        }
        return DesktopClipboard.write(forms);
    }

    private static byte[] utf(String text) {
        return text.getBytes(StandardCharsets.UTF_8);
    }

    private static String read(String format) {
        byte[] bytes = DesktopClipboard.read(format);
        return bytes == null ? null : new String(bytes, StandardCharsets.UTF_8);
    }

    @Test
    public void textKeepsItsLinesAndEveryCharacter() {
        assertTrue(write(DesktopClipboard.TEXT, "one\ntwo \uD83D\uDC3A \u72FC"));
        assertEquals("one\ntwo \uD83D\uDC3A \u72FC", read(DesktopClipboard.TEXT));
        assertTrue(DesktopClipboard.formats().contains(DesktopClipboard.TEXT));
    }

    @Test
    public void htmlComesBackAsTheFragmentWritten() {
        assertTrue(write(DesktopClipboard.HTML, "<b>caf\u00e9</b> \u72FC", DesktopClipboard.TEXT, "caf\u00e9"));
        assertEquals("<b>caf\u00e9</b> \u72FC", read(DesktopClipboard.HTML));
        assertEquals("caf\u00e9", read(DesktopClipboard.TEXT));
    }

    @Test
    public void aWriteReplacesWhatWasThere() {
        write(DesktopClipboard.HTML, "<i>old</i>");
        long before = DesktopClipboard.sequence();
        write(DesktopClipboard.TEXT, "new");
        assertNotEquals(before, DesktopClipboard.sequence());
        assertNull(DesktopClipboard.read(DesktopClipboard.HTML));
        assertFalse(DesktopClipboard.formats().contains(DesktopClipboard.HTML));
    }

    @Test
    public void filesKeepSpacesAlphabetsAndTheirCut() {
        String files = "file:///C:/a%20folder/%E7%8B%BC.png\r\nfile://server/share/b.txt\r\n";
        assertTrue(write(DesktopClipboard.FILES, files, DesktopClipboard.CUT, new byte[0]));
        assertEquals(files, read(DesktopClipboard.FILES));
        assertTrue(DesktopClipboard.formats().contains(DesktopClipboard.CUT));
        write(DesktopClipboard.FILES, files);
        assertNull(DesktopClipboard.read(DesktopClipboard.CUT));
    }

    @Test
    public void aPictureKeepsItsPixelsAndTheirAlpha() {
        byte[] picture = {2, 0, 0, 0, 2, 0, 0, 0,
                10, 20, 30, -1, 40, 50, 60, 127,
                70, 80, 90, 0, 1, 2, 3, -1};
        byte[] png = {(byte) 0x89, 'P', 'N', 'G', 1, 2, 3};
        assertTrue(write(DesktopClipboard.PNG, png, DesktopClipboard.BITMAP, picture));
        assertArrayEquals(picture, DesktopClipboard.read(DesktopClipboard.BITMAP));
        assertArrayEquals(png, DesktopClipboard.read(DesktopClipboard.PNG));
    }

    @Test
    public void aFormatOfAProgramsOwnIsCarriedAsItIs() {
        byte[] data = {0, 1, 2, 0, -1};
        assertTrue(write("application/x-wolf", data));
        assertArrayEquals(data, DesktopClipboard.read("application/x-wolf"));
        assertTrue(DesktopClipboard.formats().contains("application/x-wolf"));
    }
}
