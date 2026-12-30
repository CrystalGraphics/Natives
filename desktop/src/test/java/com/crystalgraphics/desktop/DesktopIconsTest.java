package com.crystalgraphics.desktop;

import org.junit.BeforeClass;
import org.junit.Test;

import java.util.Arrays;
import java.util.stream.Stream;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

public class DesktopIconsTest {

    @BeforeClass
    public static void onlyWhereTheSystemAnswers() {
        String os = System.getProperty("os.name");
        assumeTrue(os.startsWith("Windows") || os.startsWith("Mac"));
        // Skipping here would pass a library that does not load
        assertTrue(DesktopIcons.isAvailable());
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
    public void manyAskedAtOnceAllAnswer() {
        Stream.of("txt", "zip", "pdf", "mp3", "mp4", "png", "html", "exe").parallel()
                .forEach(type -> assertNotNull(type, DesktopIcons.forExtension(type, 16)));
    }

    @Test
    public void aProgramHasItsOwn() {
        boolean windows = System.getProperty("os.name").startsWith("Windows");
        String program = windows ? System.getenv("SystemRoot") + "\\explorer.exe"
                : "/System/Library/CoreServices/Finder.app";
        DesktopIcons.Picture own = DesktopIcons.forFile(program, 32);
        assertTrue(opaque(own) > 0);
        assertFalse(Arrays.equals(own.rgba, DesktopIcons.forExtension(windows ? "exe" : "app", 32).rgba));
    }
}
