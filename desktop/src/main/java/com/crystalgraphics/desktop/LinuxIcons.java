package com.crystalgraphics.desktop;

import java.awt.image.BufferedImage;
import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import javax.imageio.ImageIO;

/**
 * Linux's file icons: the shared MIME database names a type, and the desktop's icon theme draws it. Follows
 * freedesktop.org's shared-mime-info and Icon Theme specifications.
 */
final class LinuxIcons {

    private static final int LARGEST_FILE = 1 << 20;

    private final List<Path> iconDirs;
    private final List<String> themes = new ArrayList<>();
    private final Map<String, List<Folder>> folders = new HashMap<>();
    /** Extension to MIME type, the heaviest glob winning. */
    private final Map<String, String> types = new HashMap<>();
    private final Map<String, String> generic = new HashMap<>();

    /** One directory of a theme and the sizes it is drawn for. */
    private static final class Folder {
        final Path path;
        final int min, max;

        Folder(Path path, int min, int max) {
            this.path = path;
            this.min = min;
            this.max = max;
        }

        int distance(int size) {
            return size < min ? min - size : size > max ? size - max : 0;
        }
    }

    /**
     * @param dataDirs the XDG data directories, the user's own first
     * @param theme    the desktop's icon theme
     */
    LinuxIcons(List<Path> dataDirs, List<Path> iconDirs, String theme) {
        this.iconDirs = iconDirs;
        readTypes(dataDirs);
        add(theme, new HashSet<String>());
        add("hicolor", new HashSet<>(themes));
    }

    static LinuxIcons ofThisDesktop() {
        String home = System.getProperty("user.home");
        List<Path> data = new ArrayList<>();
        data.add(Paths.get(env("XDG_DATA_HOME", home + "/.local/share")));
        for (String each : env("XDG_DATA_DIRS", "/usr/local/share:/usr/share").split(":")) {
            if (!each.isEmpty()) data.add(Paths.get(each));
        }
        List<Path> icons = new ArrayList<>();
        icons.add(Paths.get(home, ".icons"));
        for (Path each : data) icons.add(each.resolve("icons"));
        return new LinuxIcons(data, icons, desktopTheme(Paths.get(env("XDG_CONFIG_HOME", home + "/.config"))));
    }

    private static String env(String name, String otherwise) {
        String value = System.getenv(name);
        return value == null || value.isEmpty() ? otherwise : value;
    }

    /** KDE's and GTK's settings files, then GNOME's own store. */
    private static String desktopTheme(Path config) {
        String theme = setting(config.resolve("kdeglobals"), "Icons", "Theme");
        if (theme == null && !env("XDG_CURRENT_DESKTOP", "").contains("GNOME")) {
            theme = setting(config.resolve("gtk-3.0/settings.ini"), "Settings", "gtk-icon-theme-name");
        }
        if (theme == null) theme = gsettings();
        return theme != null ? theme : "Adwaita";
    }

    private static String gsettings() {
        try {
            Process process = new ProcessBuilder("gsettings", "get", "org.gnome.desktop.interface", "icon-theme").start();
            if (!process.waitFor(2, TimeUnit.SECONDS)) {
                process.destroy();
                return null;
            }
            try (BufferedReader out = new BufferedReader(
                    new InputStreamReader(process.getInputStream(), StandardCharsets.UTF_8))) {
                String line = out.readLine();
                return line == null || line.length() < 3 ? null : line.replace("'", "").trim();
            }
        } catch (IOException e) {
            return null;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return null;
        }
    }

    private static String setting(Path file, String section, String key) {
        String value = ini(file).getOrDefault(section, new HashMap<String, String>()).get(key);
        return value == null || value.isEmpty() ? null : value;
    }

    private static Map<String, Map<String, String>> ini(Path file) {
        Map<String, Map<String, String>> out = new LinkedHashMap<>();
        Map<String, String> section = null;
        for (String line : lines(file)) {
            line = line.trim();
            if (line.startsWith("[") && line.endsWith("]")) {
                section = new HashMap<>();
                out.put(line.substring(1, line.length() - 1), section);
            } else if (section != null && !line.startsWith("#")) {
                int equals = line.indexOf('=');
                if (equals > 0) section.put(line.substring(0, equals).trim(), line.substring(equals + 1).trim());
            }
        }
        return out;
    }

    private static List<String> lines(Path file) {
        try {
            return Files.isRegularFile(file) ? Files.readAllLines(file, StandardCharsets.UTF_8) : new ArrayList<String>();
        } catch (IOException e) {
            return new ArrayList<>();
        }
    }

    private void readTypes(List<Path> dataDirs) {
        Map<String, Integer> weights = new HashMap<>();
        for (Path data : dataDirs) {
            // weight:type:glob
            for (String line : lines(data.resolve("mime/globs2"))) {
                String[] parts = line.split(":");
                if (line.startsWith("#") || parts.length < 3 || !parts[2].startsWith("*.")) continue;
                String extension = parts[2].substring(2).toLowerCase(java.util.Locale.ROOT);
                int weight;
                try {
                    weight = Integer.parseInt(parts[0]);
                } catch (NumberFormatException e) {
                    continue;
                }
                Integer held = weights.get(extension);
                if (held == null || weight > held) {
                    weights.put(extension, weight);
                    types.put(extension, parts[1]);
                }
            }
            for (String line : lines(data.resolve("mime/generic-icons"))) {
                int colon = line.indexOf(':');
                if (colon > 0 && !generic.containsKey(line.substring(0, colon))) {
                    generic.put(line.substring(0, colon), line.substring(colon + 1));
                }
            }
        }
    }

    /** A theme, then those it inherits, depth first as the specification looks them up. */
    private void add(String theme, Set<String> seen) {
        if (!seen.add(theme)) return;
        List<Folder> all = new ArrayList<>();
        String inherits = null;
        for (Path base : iconDirs) {
            Path root = base.resolve(theme);
            Map<String, Map<String, String>> index = ini(root.resolve("index.theme"));
            Map<String, String> header = index.get("Icon Theme");
            if (header == null) continue;
            inherits = header.get("Inherits");
            for (Map.Entry<String, Map<String, String>> each : index.entrySet()) {
                Map<String, String> keys = each.getValue();
                if (!keys.containsKey("Size")) continue;
                // Another copy of the theme, in another directory, may hold the same folder
                for (Path other : iconDirs) {
                    Path folder = other.resolve(theme).resolve(each.getKey());
                    if (Files.isDirectory(folder)) all.add(folder(folder, keys));
                }
            }
            break;
        }
        themes.add(theme);
        folders.put(theme, all);
        if (inherits != null) {
            for (String parent : inherits.split(",")) add(parent.trim(), seen);
        }
    }

    private static Folder folder(Path path, Map<String, String> keys) {
        int scale = number(keys.get("Scale"), 1);
        int size = number(keys.get("Size"), 48);
        String type = keys.get("Type");
        int min = size, max = size;
        if ("Scalable".equals(type)) {
            min = number(keys.get("MinSize"), size);
            max = number(keys.get("MaxSize"), size);
        } else if (!"Fixed".equals(type)) {
            int threshold = number(keys.get("Threshold"), 2);
            min = size - threshold;
            max = size + threshold;
        }
        return new Folder(path, min * scale, max * scale);
    }

    private static int number(String value, int otherwise) {
        try {
            return value == null ? otherwise : Integer.parseInt(value);
        } catch (NumberFormatException e) {
            return otherwise;
        }
    }

    /** The picture for {@code extension}'s type at {@code size}, or null where the type or the theme has none. */
    DesktopIcons.Picture picture(String extension, int size) {
        String type = types.get(extension.toLowerCase(java.util.Locale.ROOT));
        if (type == null) return null;
        List<String> names = new ArrayList<>(3);
        names.add(type.replace('/', '-'));
        if (generic.containsKey(type)) names.add(generic.get(type));
        names.add(type.substring(0, Math.max(0, type.indexOf('/'))) + "-x-generic");
        for (String theme : themes) {
            for (String name : names) {
                Path file = best(folders.get(theme), name, size);
                if (file != null) return load(file, size);
            }
        }
        return null;
    }

    private static Path best(List<Folder> folders, String name, int size) {
        Path found = null;
        int closest = Integer.MAX_VALUE;
        for (Folder folder : folders) {
            int distance = folder.distance(size);
            if (distance >= closest) continue;
            Path file = folder.path.resolve(name + ".svg");
            if (!Files.isRegularFile(file)) file = folder.path.resolve(name + ".png");
            if (Files.isRegularFile(file)) {
                found = file;
                closest = distance;
            }
        }
        return found;
    }

    private static DesktopIcons.Picture load(Path file, int size) {
        try {
            if (Files.size(file) > LARGEST_FILE) return null;
            if (file.toString().endsWith(".svg")) return DesktopIcons.Picture.svg(size, Files.readAllBytes(file));
            BufferedImage image = ImageIO.read(new File(file.toString()));
            if (image == null) return null;
            int width = image.getWidth(), height = image.getHeight();
            byte[] rgba = new byte[width * height * 4];
            int[] argb = image.getRGB(0, 0, width, height, null, 0, width);
            for (int i = 0; i < argb.length; i++) {
                rgba[i * 4] = (byte) (argb[i] >> 16);
                rgba[i * 4 + 1] = (byte) (argb[i] >> 8);
                rgba[i * 4 + 2] = (byte) argb[i];
                rgba[i * 4 + 3] = (byte) (argb[i] >>> 24);
            }
            return new DesktopIcons.Picture(width, height, rgba);
        } catch (IOException e) {
            return null;
        }
    }
}
