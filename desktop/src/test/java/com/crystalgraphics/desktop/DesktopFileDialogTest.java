package com.crystalgraphics.desktop;

import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

public class DesktopFileDialogTest {

    @Rule
    public final TemporaryFolder folder = new TemporaryFolder();

    private static final String OS = System.getProperty("os.name");

    @BeforeClass
    public static void onlyWhereTheSystemHasOne() {
        if (OS.startsWith("Windows")) {
            assertTrue(DesktopFileDialog.isAvailable());
            // A window station of our own, so no dialog appears on anyone's screen
            NativeDesktop.isolate();
        } else if (OS.startsWith("Mac")) {
            assertTrue(DesktopFileDialog.isAvailable());
        } else {
            assumeTrue("no portal in this session", DesktopFileDialog.isAvailable());
        }
    }

    /** Shows it on a thread of its own, as a caller does, and runs {@code with} until it is answered. */
    private static List<String> answered(DesktopFileDialog dialog, Runnable with) throws Exception {
        List<List<String>> got = new ArrayList<>();
        Thread showing = new Thread(() -> got.add(dialog.show(0)));
        showing.setDaemon(true);
        showing.start();
        long until = System.currentTimeMillis() + 20_000;
        while (showing.isAlive() && System.currentTimeMillis() < until) {
            with.run();
            showing.join(100);
        }
        assertFalse("the dialog was never answered", showing.isAlive());
        return got.get(0);
    }

    @Test
    public void acceptingAFolderDialogAnswersTheFolderItShows() throws Exception {
        assumeTrue("only Windows' dialog can be accepted from here", OS.startsWith("Windows"));
        File start = folder.newFolder("qu\u00eate");
        DesktopFileDialog dialog = new DesktopFileDialog("Pick", start.getCanonicalPath(), true, false);
        List<String> picked = answered(dialog, () -> dialog.answer(true));
        assertEquals(1, picked.size());
        assertEquals(start.getCanonicalPath(), new File(picked.get(0)).getCanonicalPath());
    }

    @Test
    public void closingAnswersNothing() throws Exception {
        DesktopFileDialog dialog = new DesktopFileDialog(null, folder.getRoot().getPath(), false, true, "Text", "*.txt");
        long shows = System.currentTimeMillis() + 500;
        assertTrue(answered(dialog, () -> {
            if (System.currentTimeMillis() > shows) dialog.close();
        }).isEmpty());
        assertTrue("closed before it could have shown", System.currentTimeMillis() > shows);
    }

    @Test
    public void aClosedDialogNeverShows() {
        DesktopFileDialog dialog = new DesktopFileDialog(null, null, false, false);
        dialog.close();
        assertTrue(dialog.show(0).isEmpty());
    }
}
