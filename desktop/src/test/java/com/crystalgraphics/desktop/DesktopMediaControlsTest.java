package com.crystalgraphics.desktop;

import org.junit.Test;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

public class DesktopMediaControlsTest {

    @Test
    public void aWindowsControlsShowAndClear() {
        assumeTrue(System.getProperty("os.name").startsWith("Windows"));
        assertTrue(DesktopMediaControls.isAvailable());
        long window = NativeDesktop.testWindow();
        assertTrue(DesktopMediaControls.show(window, "crystal-media-test", "", true, 5, 60));
        assertTrue(DesktopMediaControls.show(window, "crystal-media-test", "", false, 7, 0));
        assertNull(DesktopMediaControls.poll());
        DesktopMediaControls.clear();
    }
}
