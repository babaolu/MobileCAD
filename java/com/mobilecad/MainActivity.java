package com.mobilecad;

import android.app.NativeActivity;
import android.content.ActivityNotFoundException;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * NativeActivity plus opening a web page and Android's document picker, which gives the app access
 * to files it did not create without any storage permission. The picked file is copied to
 * cacheDir/import/ on a background thread and its path is passed to native code
 * (src/platform/FilePicker.cpp).
 */
public class MainActivity extends NativeActivity
{
    private static final String TAG = "MobileCAD";
    private static final int REQUEST_OPEN_FILE = 1;
    private static final int MAX_NAME_LENGTH = 80;

    // One copy at a time: the import folder is emptied before each one
    private static boolean copying = false;

    static
    {
        // NativeActivity loads the library for android_main only; this makes the JNI method visible
        System.loadLibrary("mobilecad");
    }

    /** Exactly one of path and error is non-null. */
    private static native void nativeFilePicked(String path, String displayName, String error);

    /** Called from native code on the render thread. */
    public void openFilePicker()
    {
        runOnUiThread(new ShowPicker(this));
    }

    /** Called from native code on the render thread. False if no app can show the page. */
    public boolean openWebPage(String url)
    {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        try
        {
            startActivity(intent);
            return true;
        }
        catch (ActivityNotFoundException | SecurityException e)
        {
            Log.e(TAG, "web page: no app can open it", e);
            return false;
        }
    }

    private void showPicker()
    {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try
        {
            startActivityForResult(intent, REQUEST_OPEN_FILE);
        }
        catch (ActivityNotFoundException e)
        {
            Log.e(TAG, "picker: no document picker", e);
            nativeFilePicked(null, null, "This device has no file picker.");
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data)
    {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQUEST_OPEN_FILE)
            return;
        final Uri uri = (resultCode == RESULT_OK && data != null) ? data.getData() : null;
        if (uri == null)
        {
            Log.i(TAG, "picker: cancelled");
            return;
        }
        synchronized (MainActivity.class)
        {
            if (copying)
            {
                nativeFilePicked(null, null, "Still opening the previous file.");
                return;
            }
            copying = true;
        }
        // The activity may be destroyed while the copy runs, so the thread doesn't hold on to it
        final Context context = getApplicationContext();
        new Thread(new CopyFile(context, uri), "file-import").start();
    }

    private static void copyAndReport(Context context, Uri uri)
    {
        String path = null;
        String name = null;
        String error = null;
        try
        {
            ContentResolver resolver = context.getContentResolver();
            name = queryDisplayName(resolver, uri);
            path = copyToCache(context, resolver, uri, sanitise(name)).getPath();
        }
        catch (Exception e)  // providers can throw anything
        {
            Log.e(TAG, "picker: copy failed", e);
            error = "Can't open this file: " + e.getMessage();
        }
        synchronized (MainActivity.class)
        {
            copying = false;
        }
        nativeFilePicked(path, name, error);
    }

    private static File copyToCache(Context context, ContentResolver resolver, Uri uri, String name)
            throws IOException
    {
        File dir = new File(context.getCacheDir(), "import");
        if (!dir.isDirectory() && !dir.mkdirs())
            throw new IOException("no import folder");
        File[] leftovers = dir.listFiles();
        if (leftovers != null)
        {
            for (File f : leftovers)
                f.delete();
        }

        File target = new File(dir, name);
        boolean done = false;
        try (InputStream in = resolver.openInputStream(uri);
             OutputStream out = new FileOutputStream(target))
        {
            if (in == null)
                throw new IOException("no data");
            byte[] buffer = new byte[64 * 1024];
            int n;
            while ((n = in.read(buffer)) > 0)
                out.write(buffer, 0, n);
            done = true;
        }
        finally
        {
            if (!done)
                target.delete();
        }
        return target;
    }

    private static String queryDisplayName(ContentResolver resolver, Uri uri)
    {
        String[] columns = {OpenableColumns.DISPLAY_NAME};
        try (Cursor c = resolver.query(uri, columns, null, null, null))
        {
            if (c != null && c.moveToFirst() && !c.isNull(0))
                return c.getString(0);
        }
        String last = uri.getLastPathSegment();
        return last != null ? last : "file";
    }

    /** A plain file name: no path parts or control characters, and short enough to create. */
    private static String sanitise(String name)
    {
        String s = name.replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "_").replaceAll("^\\.+", "_");
        if (s.length() > MAX_NAME_LENGTH)
        {
            int dot = s.lastIndexOf('.');
            String ext = (dot > 0 && s.length() - dot <= 10) ? s.substring(dot) : "";
            s = s.substring(0, MAX_NAME_LENGTH - ext.length()) + ext;
        }
        return s.isEmpty() ? "file" : s;
    }

    // Named static classes, not anonymous ones: javac 21 gives anonymous classes unnamed constructor
    // parameters, which crash the d8 in build-tools 34 (the version Termux uses)
    private static final class ShowPicker implements Runnable
    {
        private final MainActivity activity;

        ShowPicker(MainActivity activity)
        {
            this.activity = activity;
        }

        @Override
        public void run()
        {
            activity.showPicker();
        }
    }

    private static final class CopyFile implements Runnable
    {
        private final Context context;
        private final Uri uri;

        CopyFile(Context context, Uri uri)
        {
            this.context = context;
            this.uri = uri;
        }

        @Override
        public void run()
        {
            copyAndReport(context, uri);
        }
    }
}
