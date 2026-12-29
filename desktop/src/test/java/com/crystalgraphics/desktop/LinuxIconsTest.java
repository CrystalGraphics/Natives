package com.crystalgraphics.desktop;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Collections;

import static org.junit.Assert.*;

/** Over a theme written to disk, so it runs on any system. */
public class LinuxIconsTest {

    @Rule
    public final TemporaryFolder folder = new TemporaryFolder();

    private LinuxIcons icons;

    @Before
    public void aDesktop() throws IOException {
        Path data = folder.getRoot().toPath();
        put(data, "mime/globs2", "# comment\n50:application/x-psd:*.psd\n50:text/plain:*.txt\n"
                + "40:text/x-other:*.txt\n");
        put(data, "mime/generic-icons", "application/x-psd:image-x-generic\n");
        put(data, "icons/Mine/index.theme", "[Icon Theme]\nName=Mine\nInherits=Base\n"
                + "[16/mimetypes]\nSize=16\nType=Fixed\n[scalable]\nSize=48\nType=Scalable\nMinSize=17\nMaxSize=256\n");
        put(data, "icons/Mine/scalable/text-plain.svg", "<svg/>");
        put(data, "icons/Base/index.theme", "[Icon Theme]\nName=Base\n[16]\nSize=16\nType=Fixed\n");
        Path png = data.resolve("icons/Base/16/image-x-generic.png");
        Files.createDirectories(png.getParent());
        BufferedImage red = new BufferedImage(16, 16, BufferedImage.TYPE_INT_ARGB);
        red.setRGB(0, 0, 0xFFFF0000);
        ImageIO.write(red, "png", png.toFile());
        icons = new LinuxIcons(Collections.singletonList(data),
                Collections.singletonList(data.resolve("icons")), "Mine");
    }

    private static void put(Path data, String name, String text) throws IOException {
        Path file = data.resolve(name);
        Files.createDirectories(file.getParent());
        Files.write(file, text.getBytes(StandardCharsets.UTF_8));
    }

    @Test
    public void theThemeDrawsTheTypeTheDatabaseNames() {
        DesktopIcons.Picture text = icons.picture("TXT", 32);
        assertEquals("<svg/>", new String(text.svg, StandardCharsets.UTF_8));
    }

    @Test
    public void aParentThemesGenericPictureStandsIn() {
        DesktopIcons.Picture psd = icons.picture("psd", 16);
        assertEquals(16, psd.width);
        assertEquals((byte) 255, psd.rgba[0]);
        assertEquals(0, psd.rgba[1]);
    }

    @Test
    public void aTypeNobodyKnowsHasNone() {
        assertNull(icons.picture("zzz", 16));
    }
}
