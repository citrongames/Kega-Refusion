package io.github.citrongames.kegarefusion;

import android.content.Intent;
import android.app.ActivityManager;
import android.database.Cursor;
import android.hardware.input.InputManager;
import android.net.Uri;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.IntentFilter;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.SoundPool;
import android.util.SparseArray;
import android.view.WindowManager;
import android.os.Build;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import org.json.JSONArray;
import org.qtproject.qt.android.bindings.QtActivity;

public final class KegaActivity extends QtActivity implements InputManager.InputDeviceListener {
    private static volatile boolean ready;
    private final SparseArray<int[]> previousAxes = new SparseArray<>();
    private final android.util.SparseBooleanArray attached = new android.util.SparseBooleanArray();
    private AudioFocusRequest focus;
    private final BroadcastReceiver unplugged = new BroadcastReceiver() {
        @Override public void onReceive(Context ctx, Intent intent) {
            if (ready && AudioManager.ACTION_AUDIO_BECOMING_NOISY.equals(intent.getAction()))
                input(-1,-5,0,null);
        }
    };
    // A MotionEvent is a complete snapshot, including fingers which did not
    // move. Only take streams that start on the gameplay surface. In
    // particular, Qt still owns the menu, layout editor and Pico workspace.
    private static final class PadArea {
        final int left, top, right, bottom, generation;
        PadArea(int l,int t,int r,int b,int g) {
            left=l; top=t; right=r; bottom=b; generation=g;
        }
    }
    private volatile PadArea padArea;
    private PadArea gestureArea;
    private final float[] fingers = new float[32*3];
    public void setPadArea(int left,int top,int right,int bottom,int generation) {
        padArea=right>left && bottom>top ? new PadArea(left,top,right,bottom,generation) : null;
    }
    private static native void gameTouch(int generation,int action,int changed,int count,float[] points);
    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        final int action=event.getActionMasked();
        if (action==MotionEvent.ACTION_DOWN) {
            final PadArea area=padArea;
            final float x=event.getRawX(), y=event.getRawY();
            gestureArea=ready && area!=null && event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN)
                && x>=area.left && x<area.right && y>=area.top && y<area.bottom ? area : null;
        }
        final PadArea owner=gestureArea;
        if (owner==null) return super.dispatchTouchEvent(event);
        if (owner==padArea) {
            int count=event.getPointerCount();
            if (action==MotionEvent.ACTION_CANCEL || count>32) count=0;
            final float dx=event.getRawX()-event.getX()-owner.left;
            final float dy=event.getRawY()-event.getY()-owner.top;
            for (int i=0;i<count;++i) {
                fingers[3*i]=event.getPointerId(i);
                fingers[3*i+1]=event.getX(i)+dx;
                fingers[3*i+2]=event.getY(i)+dy;
            }
            gameTouch(owner.generation,action,event.getActionIndex(),count,fingers);
        }
        if (action==MotionEvent.ACTION_UP || action==MotionEvent.ACTION_CANCEL) gestureArea=null;
        return true;
    }

    public void minimize() { runOnUiThread(() -> moveTaskToBack(true)); }
    public boolean smallMemoryDevice() {
        ActivityManager manager=getSystemService(ActivityManager.class);
        ActivityManager.MemoryInfo info=new ActivityManager.MemoryInfo();
        manager.getMemoryInfo(info);
        return manager.isLowRamDevice() || info.totalMem <= 4L*1024*1024*1024;
    }

    public boolean lowMemory() {
        ActivityManager.MemoryInfo info=new ActivityManager.MemoryInfo();
        getSystemService(ActivityManager.class).getMemoryInfo(info);
        return info.lowMemory;
    }

    @Override public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        // UI_HIDDEN alone is not evidence that the game history must shrink.
        if (ready && level>=TRIM_MEMORY_RUNNING_LOW)
            input(-1,-6,level==TRIM_MEMORY_UI_HIDDEN && !lowMemory() ? 0 : 1,null);
    }

    @Override public void onLowMemory() {
        super.onLowMemory();
        if (ready) input(-1,-6,1,null);
    }

    private void acquireFocus() {
        if (focus == null) {
            AudioAttributes game = new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();
            focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(game).setWillPauseWhenDucked(true)
                .setOnAudioFocusChangeListener(change -> {
                    if (ready && foreground) input(-1,-4,change,null);
                }).build();
        }
        int result = getSystemService(AudioManager.class).requestAudioFocus(focus);
        input(-1,-4,result == AudioManager.AUDIOFOCUS_REQUEST_GRANTED ?
            AudioManager.AUDIOFOCUS_GAIN : AudioManager.AUDIOFOCUS_LOSS,null);
    }
    private static final int FILE = 781, TREE = 782;
    private static native void input(int device, int control, int value, String name);
    private static native void document(String uri, String name, boolean tree);
    private static native void back();

    // Only the three short UI effects use SoundPool. The audio worker
    // remains the sole owner of emulated sound and its output queue.
    private SoundPool menuPool;
    private final int[] effects = new int[3];
    private int stream;
    private boolean foreground;
    private synchronized void prepareSounds() {
        AudioAttributes attrs = new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
            .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build();
        menuPool = new SoundPool.Builder().setAudioAttributes(attrs).setMaxStreams(1).build();
        effects[0]=menuPool.load(this,R.raw.kega_move,1);
        effects[1]=menuPool.load(this,R.raw.kega_confirm,1);
        effects[2]=menuPool.load(this,R.raw.kega_back,1);
    }
    public synchronized void menuSound(int cue,float gain) {
        if (menuPool==null) return;
        if (gain<=0 || !foreground) {
            if (stream!=0) menuPool.stop(stream);
            stream=0;
        } else if (cue>=0 && cue<effects.length) {
            stream=menuPool.play(effects[cue],gain,gain,1,0,1.0f);
        } else if (stream!=0) menuPool.setVolume(stream,gain,gain);
    }
    @Override protected void onDestroy() {
        if (ready) for (int i=0;i<attached.size();++i) input(attached.keyAt(i),-2,0,null);
        synchronized(this) {
            if (menuPool!=null) menuPool.release();
            menuPool=null;
        }
        super.onDestroy();
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        // Qt 6.10 sets the fullscreen cutout mode itself from Android 11 on.
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            WindowManager.LayoutParams params = getWindow().getAttributes();
            params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(params);
        }
        prepareSounds();
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(0, () -> onBackPressed());
    }

    @Override public void onBackPressed() {
        if (ready) back();
    }

    public String mediaDirectory() {
        for (java.io.File dir : getExternalMediaDirs()) {
            if (dir != null && dir.canWrite()) return dir.getAbsolutePath();
        }
        return "";
    }

    public void startInput() {
        runOnUiThread(() -> {
            ready = true;
            if (!foreground || isDestroyed()) return;
            acquireFocus();
            // The input listener is stopped while the OS owns the activity.
            // Reconcile devices unplugged while we were in the background.
            for (int i=attached.size()-1;i>=0;--i) {
                int id = attached.keyAt(i);
                if (InputDevice.getDevice(id)==null) onInputDeviceRemoved(id);
            }
            for (int id : InputDevice.getDeviceIds()) onInputDeviceAdded(id);
        });
    }

    @Override protected void onResume() {
        super.onResume();
        synchronized(this) { foreground=true; }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        IntentFilter filter = new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(unplugged,filter,Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(unplugged,filter);
        getSystemService(InputManager.class).registerInputDeviceListener(this, null);
        if (ready) startInput();
    }

    @Override protected void onPause() {
        getSystemService(InputManager.class).unregisterInputDeviceListener(this);
        unregisterReceiver(unplugged);
        synchronized(this) { foreground=false; menuSound(-1,0); }
        if (focus!=null) getSystemService(AudioManager.class).abandonAudioFocusRequest(focus);
        gestureArea=null;
        previousAxes.clear();
        if (ready) input(-1,-3,0,null);
        super.onPause();
    }
    @Override public void onInputDeviceRemoved(int id) {
        previousAxes.remove(id);
        attached.delete(id);
        if (ready) input(id,-2,0,null);
    }
    // Some sensors advertise SOURCE_JOYSTICK with only vendor-specific axes.
    // They must not take a player slot ahead of a real controller in Auto.
    private static boolean isUsableStick(InputDevice device) {
        if (!device.supportsSource(InputDevice.SOURCE_JOYSTICK)) return false;
        for (int axis : axes)
            if (device.getMotionRange(axis,InputDevice.SOURCE_JOYSTICK)!=null) return true;
        return device.getMotionRange(MotionEvent.AXIS_BRAKE,InputDevice.SOURCE_JOYSTICK)!=null ||
               device.getMotionRange(MotionEvent.AXIS_GAS,InputDevice.SOURCE_JOYSTICK)!=null;
    }
    @Override public void onInputDeviceAdded(int id) {
        InputDevice device = InputDevice.getDevice(id);
        if (ready && device != null && !device.isVirtual() &&
            (device.supportsSource(InputDevice.SOURCE_GAMEPAD) ||
             isUsableStick(device)))
        {
            attached.put(id,true);
            input(id,-1,(device.getVendorId() << 16) | device.getProductId(),device.getName());
        } else if (ready && attached.get(id)) {
            onInputDeviceRemoved(id);
        }
    }
    @Override public void onInputDeviceChanged(int id) { onInputDeviceAdded(id); }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        if (!ready) return super.dispatchKeyEvent(e);
        if (e.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (e.getAction() == KeyEvent.ACTION_UP && !e.isCanceled()) back();
            return true;
        }
        if (!e.isFromSource(InputDevice.SOURCE_GAMEPAD) &&
            !e.isFromSource(InputDevice.SOURCE_DPAD) && !e.isFromSource(InputDevice.SOURCE_JOYSTICK))
            return super.dispatchKeyEvent(e);
        // SDL_GameControllerButton order. Game bindings remain in InputManager.
        int target;
        switch (e.getKeyCode()) {
        case KeyEvent.KEYCODE_DPAD_CENTER:
        case KeyEvent.KEYCODE_BUTTON_A: target = 0; break;
        case KeyEvent.KEYCODE_BUTTON_B: target = 1; break;
        case KeyEvent.KEYCODE_BUTTON_X: target = 2; break;
        case KeyEvent.KEYCODE_BUTTON_Y: target = 3; break;
        case KeyEvent.KEYCODE_BUTTON_SELECT: target = 4; break;
        case KeyEvent.KEYCODE_BUTTON_MODE: target = 5; break;
        case KeyEvent.KEYCODE_BUTTON_START: target = 6; break;
        case KeyEvent.KEYCODE_BUTTON_THUMBL: target = 7; break;
        case KeyEvent.KEYCODE_BUTTON_THUMBR: target = 8; break;
        case KeyEvent.KEYCODE_BUTTON_L1: target = 9; break;
        case KeyEvent.KEYCODE_BUTTON_R1: target = 10; break;
        case KeyEvent.KEYCODE_DPAD_UP: target = 11; break;
        case KeyEvent.KEYCODE_DPAD_DOWN: target = 12; break;
        case KeyEvent.KEYCODE_DPAD_LEFT: target = 13; break;
        case KeyEvent.KEYCODE_DPAD_RIGHT: target = 14; break;
        case KeyEvent.KEYCODE_BUTTON_L2: target = 20; break;
        case KeyEvent.KEYCODE_BUTTON_R2: target = 21; break;
        default: return super.dispatchKeyEvent(e);
        }
        if (e.getRepeatCount() == 0) input(e.getDeviceId(),target,
            e.getAction() == KeyEvent.ACTION_DOWN ? 1 : 0,null);
        return true;
    }

    private static final int[] axes = { MotionEvent.AXIS_X, MotionEvent.AXIS_Y,
        MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_LTRIGGER,
        MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y };
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (!ready || !attached.get(e.getDeviceId()) || !e.isFromSource(InputDevice.SOURCE_JOYSTICK)
                || e.getAction() != MotionEvent.ACTION_MOVE)
            return super.dispatchGenericMotionEvent(e);
        int[] previous=previousAxes.get(e.getDeviceId());
        if (previous==null) {
            previous=new int[axes.length];
            previousAxes.put(e.getDeviceId(),previous);
        }
        for (int i=0; i<axes.length; i++) {
            float value = e.getAxisValue(axes[i]);
            if (i==4) value = Math.max(value,e.getAxisValue(MotionEvent.AXIS_BRAKE));
            if (i==5) value = Math.max(value,e.getAxisValue(MotionEvent.AXIS_GAS));
            int sample=Math.round(value*32767);
            if (previous[i]!=sample) {
                previous[i]=sample;
                input(e.getDeviceId(),32+i,sample,null);
            }
        }
        return true;
    }

    public void chooseDocument(boolean tree) {
        runOnUiThread(() -> {
            Intent intent = new Intent(tree ? Intent.ACTION_OPEN_DOCUMENT_TREE : Intent.ACTION_OPEN_DOCUMENT);
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            if (!tree) intent.addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
            try { startActivityForResult(intent,tree ? TREE : FILE); }
            catch (RuntimeException ex) { document("","error",tree); }
        });
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        if (request != FILE && request != TREE) { super.onActivityResult(request,result,data); return; }
        if (result != RESULT_OK || data == null || data.getData() == null) {
            document("","",request == TREE);
            return;
        }
        final boolean tree = request == TREE;
        final Uri uri = data.getData();
        new Thread(() -> {
            try {
                getContentResolver().takePersistableUriPermission(uri,Intent.FLAG_GRANT_READ_URI_PERMISSION);
                Uri item = tree ? DocumentsContract.buildDocumentUriUsingTree(uri,DocumentsContract.getTreeDocumentId(uri)) : uri;
                try (Cursor c = getContentResolver().query(item,new String[]{Document.COLUMN_DISPLAY_NAME},null,null,null)) {
                    if (c != null && c.moveToFirst()) {
                        document(uri.toString(),c.getString(0),tree);
                        return;
                    }
                }
            } catch (RuntimeException ex) { }
            document("","error",tree);
        },"KegaDocument").start();
    }

    // One provider request per directory, always off the Android UI thread.
    public static String entries(android.content.Context ctx,String value,boolean tree,boolean children) {
        try {
            Uri uri = Uri.parse(value);
            if (tree && !DocumentsContract.isDocumentUri(ctx,uri))
                uri = DocumentsContract.buildDocumentUriUsingTree(uri,DocumentsContract.getTreeDocumentId(uri));
            if (children) uri = DocumentsContract.buildChildDocumentsUriUsingTree(uri,DocumentsContract.getDocumentId(uri));
            JSONArray result = new JSONArray();
            String[] columns = { Document.COLUMN_DISPLAY_NAME, Document.COLUMN_DOCUMENT_ID,
                Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE, Document.COLUMN_LAST_MODIFIED };
            try (Cursor c = ctx.getContentResolver().query(uri,columns,null,null,null)) {
                if (c == null) return "";
                while (c.moveToNext()) {
                    Uri item = children ? DocumentsContract.buildDocumentUriUsingTree(uri,c.getString(1)) : uri;
                    result.put(new JSONArray().put(c.getString(0)).put(item.toString())
                        .put(Document.MIME_TYPE_DIR.equals(c.getString(2)))
                        .put(c.isNull(3) ? -1 : c.getLong(3)).put(c.getLong(4)));
                    if (result.length() > 50000) return "";
                }
            }
            return result.toString();
        } catch (RuntimeException ex) { return ""; }
    }

    public static int openRead(android.content.Context ctx,String uri) {
        try (android.os.ParcelFileDescriptor p = ctx.getContentResolver().openFileDescriptor(Uri.parse(uri),"r")) {
            return p == null ? -1 : p.detachFd();
        } catch (Exception ex) { return -1; }
    }
}
