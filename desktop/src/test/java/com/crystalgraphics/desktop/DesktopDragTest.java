package com.crystalgraphics.desktop;

import org.junit.BeforeClass;
import org.junit.Test;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

/**
 * The window's drop target, called as another program's drag would call it: no pointer moves. Dragging out runs on
 * real input; on X11 the test makes that input itself, elsewhere it's tried by hand.
 */
public class DesktopDragTest {

    private static long window;

    @BeforeClass
    public static void aHiddenWindow() {
        assumeTrue(DesktopClipboard.isAvailable());
        window = NativeDesktop.testWindow();
        assumeTrue(window != 0);
    }

    private static boolean watch(DesktopDrag.Target target) {
        return DesktopDrag.watch(window, NativeDesktop.testDisplay(), target);
    }

    private static class Recorder implements DesktopDrag.Target {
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
        assertTrue(watch(recorder));
        assertFalse("twice", watch(new Recorder()));
        assertEquals(DesktopDrag.COPY, dropText("five \uD83D\uDC3A"));
        DesktopDrag.unwatch(window);
        assertEquals("over 20,30", recorder.seen.get(0));
        assertTrue(recorder.seen.toString(), recorder.seen.contains("drop [text/plain] five \uD83D\uDC3A"));
        assertEquals("unwatched", -1, dropText("late"));
    }

    @Test
    public void aRefusedDragIsNeverDropped() {
        Recorder recorder = new Recorder();
        assertTrue(watch(recorder));
        assertEquals(DesktopDrag.NONE, dropText("no"));
        DesktopDrag.unwatch(window);
        assertEquals("leave", recorder.seen.get(recorder.seen.size() - 1));
    }

    @Test
    public void aTargetThatAcceptsWhileThePointerRestsGetsTheDrop() {
        assumeTrue("linux".equalsIgnoreCase(System.getProperty("os.name")));
        Recorder recorder = new Recorder() {
            @Override
            public int over(DesktopDrag.Incoming drag) {
                super.over(drag);
                return seen.size() > 1 ? DesktopDrag.COPY : DesktopDrag.NONE;
            }
        };
        assertTrue(watch(recorder));
        assertEquals(recorder.seen.toString(), DesktopDrag.COPY, dropText("late yes"));
        DesktopDrag.unwatch(window);
        assertTrue(recorder.seen.toString(), recorder.seen.contains("drop [text/plain] late yes"));
    }

    @Test
    public void aTargetThatThrowsRefusesAndTheWindowGoesOn() {
        assertTrue(watch(new DesktopDrag.Target() {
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

    @Test
    public void aTargetMayUnwatchFromInsideItsOwnDrop() {
        Recorder recorder = new Recorder() {
            @Override
            public int drop(DesktopDrag.Incoming drag) {
                DesktopDrag.unwatch(window);
                return super.drop(drag);
            }
        };
        recorder.answer = DesktopDrag.COPY;
        assertTrue(watch(recorder));
        dropText("close");
        assertTrue(recorder.seen.toString(), recorder.seen.contains("drop [text/plain] close"));
        assertEquals("unwatched", -1, dropText("late"));
    }

    @Test
    public void aDragOutIsTakenByTheWindowItIsLetGoOver() {
        assumeTrue("linux".equalsIgnoreCase(System.getProperty("os.name")));
        Recorder recorder = new Recorder();
        recorder.answer = DesktopDrag.COPY;
        assertTrue(watch(recorder));
        assumeTrue("no XTest", NativeDesktop.testPointer(window, 20, 30, 1));
        final int[] frames = {0};
        int done = DesktopDrag.start(Collections.singletonMap(DesktopClipboard.TEXT, "out".getBytes(StandardCharsets.UTF_8)),
                DesktopDrag.COPY | DesktopDrag.MOVE, new Runnable() {
                    @Override
                    public void run() {
                        NativeDesktop.testEvents();
                        int frame = ++frames[0];
                        if (frame == 3) NativeDesktop.testPointer(window, 40, 50, -1);
                        // Let go once it has had time to hear the target; the second is in case the first is lost
                        if (frame == 20 || frame == 400) NativeDesktop.testPointer(window, 40, 50, 0);
                    }
                });
        DesktopDrag.unwatch(window);
        assertEquals(recorder.seen.toString(), DesktopDrag.COPY, done);
        assertTrue(recorder.seen.toString(), recorder.seen.contains("over 40,50"));
        assertTrue(recorder.seen.toString(), recorder.seen.contains("drop [text/plain] out"));
    }
}
