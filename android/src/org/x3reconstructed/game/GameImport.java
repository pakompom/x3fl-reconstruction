package org.x3reconstructed.game;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.Locale;
import java.util.stream.Stream;

// Catalog reads need seekable files, including when a documents provider only supplies a stream.
final class GameImport {
    interface Progress {
        void update(String filename, long copied, long total);
    }

    private static final String[] COLUMNS = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME,
                                            Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE};
    private static final String DATA_FOLDERS =
            "loadscr|mov|scripts|soundtrack|t|mods|director|maps|types|objects|dds|tex|s|" +
            "cutscenes|animations|particles|profiles";

    private static final class Entry {
        final Uri uri;
        final File file;
        final long size;

        Entry(Uri uri, File file, long size) {
            this.uri = uri;
            this.file = file;
            this.size = size;
        }
    }

    private final ContentResolver resolver;
    private final Uri tree;
    private final ArrayList<Entry> entries = new ArrayList<>();
    private long total;

    GameImport(ContentResolver resolver, Uri tree) {
        this.resolver = resolver;
        this.tree = tree;
    }

    static boolean hasCatalog(File directory) {
        File index = new File(directory, "01.cat");
        File data = new File(directory, "01.dat");
        return index.isFile() && index.length() > 0 && data.isFile() && data.length() > 0;
    }

    private static void checkCancelled() throws InterruptedIOException {
        if (Thread.currentThread().isInterrupted()) {
            throw new InterruptedIOException();
        }
    }

    private void scan(String parent, File folder, boolean base, boolean catalog) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent);
        boolean index = false, data = false;
        try (Cursor cursor = resolver.query(children, COLUMNS, null, null, null)) {
            if (cursor == null || cursor.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING)) {
                throw new IOException("Folder unavailable. Choose a local copy of the game.");
            }
            while (cursor.moveToNext()) {
                checkCancelled();
                String id = cursor.getString(0);
                String name = cursor.getString(1);
                if (name == null || name.isEmpty() || name.startsWith(".") || name.contains("/") ||
                        name.contains("\\") || name.indexOf(0) >= 0) {
                    continue;
                }
                boolean directory = Document.MIME_TYPE_DIR.equals(cursor.getString(2));
                boolean expansion = false;
                if (catalog) {
                    name = name.toLowerCase(Locale.ROOT);
                    if (directory) {
                        expansion = base && (name.equals("addon") || name.equals("addon2"));
                        if (!expansion && !name.matches(DATA_FOLDERS)) {
                            continue;
                        }
                    } else if (!name.matches("[0-9]+\\.(cat|dat)|lang\\.dat|res\\.dat|x3files\\.xml")) {
                        continue;
                    }
                }
                File target = new File(folder, name);
                if (directory) {
                    scan(id, target, false, expansion);
                    continue;
                }
                long size = cursor.isNull(3) ? -1 : cursor.getLong(3);
                index |= name.equals("01.cat") && size != 0;
                data |= name.equals("01.dat") && size != 0;
                entries.add(new Entry(DocumentsContract.buildDocumentUriUsingTree(tree, id), target, size));
                total = size < 0 || total < 0 ? -1 : total + size;
            }
        }
        if (catalog && (!index || !data)) {
            throw new IOException(base ? "Choose the game folder containing 01.cat and 01.dat."
                                       : "Catalog missing in " + folder.getName() + ".");
        }
    }

    private static void clearStaging(File stage) throws IOException {
        if (stage.exists()) {
            try (Stream<Path> paths = Files.walk(stage.toPath())) {
                for (Path path : (Iterable<Path>) paths.sorted(Comparator.reverseOrder())::iterator) {
                    Files.delete(path);
                }
            }
        }
    }

    void copy(File destination, Progress progress) throws IOException {
        File stage = new File(destination.getParentFile(), ".importing");
        clearStaging(stage);
        String rootId = DocumentsContract.getTreeDocumentId(tree);
        Uri root = DocumentsContract.buildDocumentUriUsingTree(tree, rootId);
        try (Cursor cursor = resolver.query(root, new String[] {Document.COLUMN_DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToNext()) {
                String name = cursor.getString(0);
                if ("addon".equalsIgnoreCase(name) || "addon2".equalsIgnoreCase(name)) {
                    throw new IOException("Choose the parent folder containing " + name + ".");
                }
            }
        }
        scan(rootId, stage, true, true);
        if (total > destination.getParentFile().getUsableSpace()) {
            throw new IOException("Not enough space for the game. Free some storage and try again.");
        }
        byte[] buffer = new byte[256 * 1024];
        long copied = 0, lastUpdate = 0;
        try {
            for (Entry entry : entries) {
                checkCancelled();
                Files.createDirectories(entry.file.getParentFile().toPath());
                try (InputStream in = resolver.openInputStream(entry.uri);
                     FileOutputStream out = new FileOutputStream(entry.file)) {
                    if (in == null) {
                        throw new IOException("Cannot read " + entry.file.getName());
                    }
                    int count;
                    while ((count = in.read(buffer)) != -1) {
                        checkCancelled();
                        out.write(buffer, 0, count);
                        copied += count;
                        long now = SystemClock.uptimeMillis();
                        if (now - lastUpdate >= 125) {
                            progress.update(entry.file.getName(), copied, total);
                            lastUpdate = now;
                        }
                    }
                }
                if (entry.size >= 0 && entry.file.length() != entry.size) {
                    throw new IOException("Incomplete copy of " + entry.file.getName());
                }
            }
            checkCancelled();
            if (!hasCatalog(stage)) {
                throw new IOException("The base catalogs are empty.");
            }
            // Publish only the finished install. Never overwrite a manually copied game.
            Files.move(stage.toPath(), destination.toPath());
        } finally {
            clearStaging(stage);
        }
    }
}
