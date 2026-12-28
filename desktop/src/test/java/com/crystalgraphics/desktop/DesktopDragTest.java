package com.crystalgraphics.desktop;

import org.junit.BeforeClass;
import org.junit.Test;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

/**
 * The window's drop target, called as another program's drag would call it: no pointer moves. Dragging out runs the
 * system's own loop on real input, so it's tried by hand.
 */
public class DesktopDragTest {

    private static long window;

    @BeforeClass
    public static void aHiddenWindow() {
        assumeTrue(DesktopClipboard.isAvailable());
        window = NativeDesktop.testWindow();
        assumeTrue(window != 0);
    }

    private static final class Recorder implements DesktopDrag.Target {
        final List<String> seen = new ArrayList<>();
        int answer;

        @Override
        public int over(DesktopDrag.Incoming drag) {
            seen.add("over " + drag.x() + "," + drag.y());
            return answer;
        }

        @Override
        public int drop(DesktopDrag.Incoming drag) {
            byte[] text = drag.read(DesktopClipboard.TEXT);
            seen.add("drop " + drag.formats() + " " + new String(text, StandardCharsets.UTF_8));
            return DesktopDrag.COPY;
        }

        @Override
        public void leave() {
            seen.add("leave");
        }
    }

    private static int dropText(String text) {
        return NativeDesktop.testDrop(window, new String[] {DesktopClipboard.TEXT},
                new byte[][] {text.getBytes(StandardCharsets.UTF_8)}, 20, 30, DesktopDrag.COPY | DesktopDrag.MOVE);
    }

    @Test
    public void aDropArrivesWhereItWasLetGoWithItsText() {
        Recorder recorder = new Recorder();
        recorder.answer = DesktopDrag.COPY;
        assertTrue(DesktopDrag.watch(window, recorder));
        assertFalse("twice", DesktopDrag.watch(window, new Recorder()));
        assertEquals(DesktopDrag.COPY, dropText("five \uD83D\uDC3A"));
        DesktopDrag.unwatch(window);
        assertEquals("over 20,30", recorder.seen.get(0));
        assertTrue(recorder.seen.toString(), recorder.seen.contains("drop [text/plain] five \uD83D\uDC3A"));
        assertEquals("unwatched", -1, dropText("late"));
    }

    @Test
    public void aRefusedDragIsNeverDropped() {
        Recorder recorder = new Recorder();
        assertTrue(DesktopDrag.watch(window, recorder));
        assertEquals(DesktopDrag.NONE, dropText("no"));
        DesktopDrag.unwatch(window);
        assertEquals("leave", recorder.seen.get(recorder.seen.size() - 1));
    }

    @Test
    public void aTargetThatThrowsRefusesAndTheWindowGoesOn() {
        assertTrue(DesktopDrag.watch(window, new DesktopDrag.Target() {
            @Override
            public int over(DesktopDrag.Incoming drag) {
                throw new IllegalStateException("expected by this test");
            }

            @Override
            public int drop(DesktopDrag.Incoming drag) {
                return DesktopDrag.COPY;
            }
        }));
        assertEquals(DesktopDrag.NONE, dropText("boom"));
        DesktopDrag.unwatch(window);
    }
}
