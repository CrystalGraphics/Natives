package com.crystalgraphics.desktop;

import org.junit.BeforeClass;
import org.junit.Test;

import java.util.Arrays;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

public class DesktopIconsTest {

    @BeforeClass
    public static void onlyWhereTheSystemAnswers() {
        assumeTrue(DesktopIcons.isAvailable() && System.getProperty("os.name").startsWith("Windows"));
    }

    private static int opaque(DesktopIcons.Picture picture) {
        assertNotNull(picture);
        assertEquals(picture.width * picture.height * 4, picture.rgba.length);
        int count = 0;
        for (int i = 3; i < picture.rgba.length; i += 4) if (picture.rgba[i] != 0) count++;
        return count;
    }

    @Test
    public void aTypeHasAPictureWithoutAFile() {
        assertTrue(opaque(DesktopIcons.forExtension("txt", 32)) > 0);
        assertTrue(DesktopIcons.forExtension("txt", 16).width < DesktopIcons.forExtension("txt", 48).width);
    }

    @Test
    public void aProgramHasItsOwn() {
        String explorer = System.getenv("SystemRoot") + "\\explorer.exe";
        DesktopIcons.Picture own = DesktopIcons.forFile(explorer, 32);
        assertTrue(opaque(own) > 0);
        assertFalse(Arrays.equals(own.rgba, DesktopIcons.forExtension("exe", 32).rgba));
    }
}
