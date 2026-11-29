# Modern Combat: Sandstorm HD (Gameloft, 2010) — Java layer analysis

Package `com.gameloft.android.GAND.GloftMCHP`, versionName **3.4.2**, versionCode **342**
(`AndroidManifest.xml`, decoded with `tools/dex_mc1.py manifest`).
DEX is `classes.dex` (316,796 bytes, dex 035): 114 classes, 1,471 method ids,
**23 `ACC_NATIVE` methods in 5 classes**, 880 methods with code.

Artifacts:

| file | what |
|---|---|
| `tools/dex_mc1.py` | pure-Python DEX + AXML reader (classes / class / natives / calls / callers / manifest) |
| `docs/analysis/mc1_java_report.md` | this report |

Everything below was read out of the bytecode (instruction-level) and cross-checked
against `libsandstorm.so` (23 `Java_…` exports + the JNI name/signature table at
file offset `0x40ccf8` and the cached-id symbol names `mClassGLSandstorm`,
`mClassGLResLoader`, `mClassGLMediaPlayer`, `mMethod…`, `…ID`).

---

## 1. The six key entry points — exact JNI signatures

All 23 natives are listed; the ones the port must call on boot are marked **BOOT**.
`jclass` = declared `static`; `jobject` = instance method.

### `com.gameloft.android.GAND.GloftMCHP.Sandstorm` (extends `android.app.Activity`)

| Java declaration | JNI prototype |
|---|---|
| `public static native void nativeInit()` **BOOT** | `void JNICALL Java_…_Sandstorm_nativeInit(JNIEnv*, jclass)` |
| `private static native void nativeSetOnKeyDown(int)` | `(JNIEnv*, jclass, jint keyCode)` |
| `private static native void nativeSetOnKeyUp(int)` | `(JNIEnv*, jclass, jint keyCode)` |
| `private native void nativeTouchPressed(int,int,int)` | `(JNIEnv*, jobject, jint x, jint y, jint id)` |
| `private native void nativeTouchMoved(int,int,int)` | `(JNIEnv*, jobject, jint x, jint y, jint id)` |
| `private native void nativeTouchReleased(int,int,int)` | `(JNIEnv*, jobject, jint x, jint y, jint id)` |
| `private native void nativeAccelerometer(float,float,float)` | `(JNIEnv*, jobject, jfloat, jfloat, jfloat)` |
| `private native void nativeOrientation(float,float,float)` | `(JNIEnv*, jobject, jfloat, jfloat, jfloat)` — **no Java caller** |
| `private native int nativeCanInterrupt()` | `(JNIEnv*, jobject)` |
| `public native void nativeSmsUnlockerEnd()` | `(JNIEnv*, jobject)` — called from `SmsReceiver.onReceive` |
| `private native void nativeEnd()` | `(JNIEnv*, jobject)` — **no Java caller** |

### `…SandstormRenderer` (implements `GLSurfaceView.Renderer`)

| Java declaration | JNI prototype |
|---|---|
| `private native void nativeInit(int,int,int,int,int)` **BOOT** | `(JNIEnv*, jobject, jint, jint, jint, jint, jint)` |
| `private static native void nativeRender()` **BOOT** | `(JNIEnv*, jclass)` |
| `private static native void nativeResize(int,int)` **BOOT** | `(JNIEnv*, jclass, jint w, jint h)` |
| `private native void nativeGetJNIEnv()` **BOOT** | `(JNIEnv*, jobject)` |
| `private native void nativeDestroy()` **BOOT** | `(JNIEnv*, jobject)` |

### `…SandstormGLSurfaceView` (extends `android.opengl.GLSurfaceView`)

| Java declaration | JNI prototype |
|---|---|
| `private native void nativePause()` | `(JNIEnv*, jobject)` |
| `private native void nativeResume()` | `(JNIEnv*, jobject)` |

### `…GLMediaPlayer` (audio/voice/movie front end)

| Java declaration | JNI prototype |
|---|---|
| `private static native void nativeInit()` **BOOT** | `(JNIEnv*, jclass)` |
| `private static native int nativeGetTotalSounds()` **BOOT** | `(JNIEnv*, jclass)` |
| `private static native int nativeGetTotalSoundsOfSameInstance()` **BOOT** | `(JNIEnv*, jclass)` |
| `private static native void nativeSetStopOnMusic(int)` | `(JNIEnv*, jclass, jint)` — **no Java caller** |

### `…GLResLoader` (resource provider)

| Java declaration | JNI prototype |
|---|---|
| `private static native void nativeInit(int)` **BOOT** | `(JNIEnv*, jclass, jint mode)` |

`.so` export check: `nm_def.txt` contains exactly these 23 `Java_com_gameloft_android_GAND_GloftMCHP_*`
symbols — one per native, no extras, none missing
(`Sandstorm`: 11, `SandstormRenderer`: 5, `SandstormGLSurfaceView`: 2, `GLMediaPlayer`: 4, `GLResLoader`: 1).

---

## 2. Boot / lifecycle call order (Java side)

### 2.1 `Sandstorm.<clinit>` — when the class is first touched

```
0x007a: System.loadLibrary("sandstorm")      <- JNI_OnLoad + native registration
0x0085: number_trophy = new int[100]
```
`Sandstorm.onCreate` itself calls **no** native; it only builds the view and does
licence/billing setup. All natives are reached from the GLSurfaceView callbacks.

### 2.2 `Sandstorm.onCreate(Bundle)` (abridged, with bytecode offsets)

```
0x04  super.onCreate
0x0b  getWindow().setFlags(1152, 1152)        // FLAG_FULLSCREEN|FLAG_KEEP_SCREEN_ON
0x0f  setVolumeControlStream(3)               // STREAM_MUSIC
0x12  requestWindowFeature(1)                 // NO_TITLE
0x1d  m_bEnableKeyboard = (Resources.getConfiguration().keyboard > 1) ? 1 : 0
0x24  isPausing = false
0x26  mGLView = new SandstormGLSurfaceView(this)   // ctor creates SandstormRenderer
0x2f  setContentView(mGLView)
0x3a  mNetworkInfo = (TelephonyManager)getSystemService("phone")
0x40  mCurrentLang = getLanguage(Locale.getISO3Language(), Locale.getISO3Country())
0x4e  mThis = this
0x50  if (Build.MANUFACTURER.toLowerCase().indexOf("htc") != -1) mbUseATC = true
0x61  DontSendBackground = 9999
0x65  SUtils.setContext(this)
0x6a  LicenseManagement.setContext(this)
0x6d  if (IsDemo() != 1 && LicenseManagement.ValidateGame()
0x80       && new ServerInfo().getUpdateProfileInfo()) {
0x8c        ServerInfo.getOfflineProfilesInfo(this);
0x95        ServerInfo.getUnlockProfile().setBilling_type("SMS");
      }
0x9a  DontSendBackground = 0
```
`SandstormGLSurfaceView.<init>` creates `SandstormRenderer(ctx)` and `setRenderer(...)`;
`SandstormRenderer.mContext` is a static field used by all resource lookups.

### 2.3 First surface — `SandstormRenderer.onSurfaceCreated(GL10, EGLConfig)`

This is **the boot sequence** (offsets 0x0000–0x0035 of the method):

```
0x06  GLDebug.debugMessage(2, "Asphalt5Renderer", "onSurfaceCreated")   // Java logging only
0x09  SandstormRenderer.nativeGetJNIEnv()          // 1. caches JNIEnv/JavaVM for callbacks
0x0c  GLResLoader.init()                           // 2. Java: nativeInit(0) then mRes/mAssets
0x0f  GLMediaPlayer.init()                         // 3. Java: see below
0x12  Sandstorm.nativeInit()                       // 4. caches all jclass/jmethodIDs
0x15  while (mDevice_W == -1 || mDevice_H == -1) Thread.sleep(50)   // 5. wait for onSizeChanged
0x28  SandstormRenderer.nativeInit(m_bEnableKeyboard, 1, mDevice_W, mDevice_H, mCurrentLang)
```

`GLMediaPlayer.init()` (`()V`, offsets 0x00–0x08) expands to:

```
nativeGetTotalSounds()                 -> v0
nativeGetTotalSoundsOfSameInstance()   -> v1
init(v0, v1)  // (II)V, calls nativeInit() at its offset 0x06, then allocates
              // SoundPool/MediaPlayer arrays, m_bInit = true
```

So the flattened boot order is:

1. `SandstormRenderer_nativeGetJNIEnv()`
2. `GLResLoader_nativeInit(0)`
3. `GLMediaPlayer_nativeGetTotalSounds()`
4. `GLMediaPlayer_nativeGetTotalSoundsOfSameInstance()`
5. `GLMediaPlayer_nativeInit()`
6. `Sandstorm_nativeInit()`
7. `SandstormRenderer_nativeInit(m_bEnableKeyboard, 1, mDevice_W, mDevice_H, mCurrentLang)`

**Exact five arguments** (bytecode at `onSurfaceCreated` 0x28–0x32):

```
0x28: sget v1, Sandstorm.m_bEnableKeyboard:I
0x2a: const/4 v2, #1                     <-- constant 1
0x2b: sget v3, SandstormGLSurfaceView.mDevice_W:I
0x2d: sget v4, SandstormGLSurfaceView.mDevice_H:I
0x2f: sget v5, Sandstorm.mCurrentLang:I
0x31: move-object v0, v7                 <-- this
0x32: invoke-direct/range {v0..v5}, SandstormRenderer.nativeInit(IIIII)V
```

| # | value | meaning |
|---|---|---|
| 1 | `m_bEnableKeyboard` | 1 if `Configuration.keyboard > 1` (hardware QWERTY present), else 0 |
| 2 | `1` | literal constant in the Java source |
| 3 | `mDevice_W` | surface width, set by `SandstormGLSurfaceView.onSizeChanged(w,h,oldw,oldh)` |
| 4 | `mDevice_H` | surface height, same |
| 5 | `mCurrentLang` | 0 EN, 1 FR, 2 DE, 3 ES, 4 IT, 5 JP, 6 PT-BR, 7 PT-PT (`getLanguage(iso3Lang, iso3Country)`) |

`mDevice_W/H` are static ints initialised to **-1** in
`SandstormGLSurfaceView.<clinit>` and written in `onSizeChanged` (`sput` of the new
`w`/`h`); the renderer spin-waits for them, so `nativeInit` can block forever if
the surface is created before a size is known.

### 2.4 Per-frame / resize / teardown

```
onSurfaceChanged(GL10, w, h)      -> SandstormRenderer.nativeResize(w, h)
onDrawFrame(GL10)                 -> GLMediaPlayer.update()      // Java body is empty: `return-void`
                                     SandstormRenderer.nativeRender()
                                     busy-wait to 40 ms/frame (FPS=25, FRAME_TIME=40)
surfaceDestroyed(GL10)            -> SandstormRenderer.nativeDestroy()
```

### 2.5 Focus / pause / resume

`SandstormGLSurfaceView.onWindowFocusChanged(boolean hasFocus)`:

```
hasFocus true  -> SandstormGLSurfaceView.nativeResume()
hasFocus false -> GLMediaPlayer.suspend();  SandstormGLSurfaceView.nativePause()
```

`Sandstorm.onPause()` → `SandstormPause(true)`:

```
if (isPausing) return;
while (nativeCanInterrupt() != 0) Thread.sleep(10);   // wait until engine says it can pause
if (mGLView != null) mGLView.onPause();               // GLSurfaceView pauses -> surfaceDestroyed -> nativeDestroy
GLMediaPlayer.stopAllInstallerSounds();
if (sendToBackground) moveTaskToBack(true);
isPausing = true;
```
`onPause` calls `SandstormPause(true)`; `onWindowFocusChanged(false)` calls
`SandstormPause(false)` after decrementing `DontSendBackground` when it is > 0.

`Sandstorm.onResume()` → `SandstormResume()`:

```
if (!isPausing) return;
isPausing = false;
if (GLMediaPlayer.VideoLogoPlaying) GLMediaPlayer.ResumeMovie();
if (mGLView != null && !VideoLogoPlaying) mGLView.onResume();   // -> surfaceCreated again -> full boot sequence
mSensorManager = getSystemService("sensor");
m_Accelerometer = mSensorManager.getDefaultSensor(1);
mSensorManager.registerListener(this, m_Accelerometer, 2);      // SENSOR_DELAY_GAME
```

`onStop()`: `super.onStop`, `unregisterListener(this)`, `stopAllInstallerSounds()`.
`onStart()`, `onRestart()`: `super` only.  `onDestroy()`: `SUtils.release()`, `super`.

### 2.6 Input

* `onTouchEvent(MotionEvent)` — see bytecode 0x00–0x74:
  * `ACTION_DOWN (0)`: `nativeTouchPressed(x0, y0, 0)`
  * `ACTION_POINTER_DOWN (5)`: `nativeTouchPressed(x(idx), y(idx), idx)` where
    `idx = (action & 0xff00) >> 8`
  * `ACTION_MOVE (2)`: for each pointer i: `id = getPointerId(i)`,
    `nativeTouchMoved(x(id), y(id), id)`
  * `ACTION_POINTER_UP (6)`: `nativeTouchReleased(x(idx), y(idx), idx)`
  * `ACTION_UP (1)`: for each pointer: `nativeTouchReleased(x(id), y(id), id)`
  * always returns `true`; coordinates are `float-to-int` pixels.
* `onKeyDown/onKeyUp(keyCode, event)`: always `nativeSetOnKeyDown/Up(keyCode)`,
  then return `false` for key codes 24/25/27 (VOLUME_UP / VOLUME_DOWN / CAMERA),
  `true` for everything else (consumed).
* `onSensorChanged`: only `Sensor.TYPE_ACCELEROMETER (1)`:
  `nativeAccelerometer(values[0], values[1], values[2])`.
* `nativeOrientation` is never called by this dex.

### 2.7 Where each native is called from (complete)

| native | call site(s) |
|---|---|
| `Sandstorm.nativeInit` | `SandstormRenderer.onSurfaceCreated` 0x12 (1 site) |
| `Sandstorm.nativeSetOnKeyDown/Up` | `Sandstorm.onKeyDown/Up` 0x00 |
| `Sandstorm.nativeTouchPressed` | `Sandstorm.onTouchEvent` 0x1e, 0x2e |
| `Sandstorm.nativeTouchMoved` | `Sandstorm.onTouchEvent` 0x45 |
| `Sandstorm.nativeTouchReleased` | `Sandstorm.onTouchEvent` 0x58, 0x6e |
| `Sandstorm.nativeAccelerometer` | `Sandstorm.onSensorChanged` 0x17 |
| `Sandstorm.nativeCanInterrupt` | `Sandstorm.SandstormPause` 0x05 |
| `Sandstorm.nativeSmsUnlockerEnd` | `SmsReceiver.onReceive` 0x93 |
| `Sandstorm.nativeOrientation`, `Sandstorm.nativeEnd`, `GLMediaPlayer.nativeSetStopOnMusic` | **none** |
| `SandstormRenderer.nativeGetJNIEnv` | `onSurfaceCreated` 0x09 |
| `SandstormRenderer.nativeInit` | `onSurfaceCreated` 0x32 |
| `SandstormRenderer.nativeRender` | `onDrawFrame` 0x09 |
| `SandstormRenderer.nativeResize` | `onSurfaceChanged` 0x08 |
| `SandstormRenderer.nativeDestroy` | `surfaceDestroyed` 0x08 |
| `SandstormGLSurfaceView.nativeResume/Pause` | its `onWindowFocusChanged` 0x1b / 0x22 |
| `GLMediaPlayer.nativeInit` | `GLMediaPlayer.init(II)` 0x06 |
| `GLMediaPlayer.nativeGetTotalSounds` | `GLMediaPlayer.init()` 0x00 |
| `GLMediaPlayer.nativeGetTotalSoundsOfSameInstance` | `GLMediaPlayer.init()` 0x04 |
| `GLResLoader.nativeInit` | `GLResLoader.init()` 0x01, argument `0` |

---

## 3. Engine → Java callbacks

`libsandstorm.so` keeps a name/signature table at file offset `0x40ccf8` (55
entries) and caches the ids in globals (`mClassGLSandstorm`,
`mClassGLResLoader`, `mClassGLMediaPlayer`, `mMethod…`, `…ID`).  The table only
names three Java classes; `SandstormRenderer` / `SandstormGLSurfaceView` are
native-only.  `Sandstorm_nativeInit` is the function that populates this cache
(its disassembly does `FindClass`/`GetStaticMethodID` for every entry), which is
why it must be called before any callback is used.

All callbacks below are `public static` unless noted; the port must answer them
from its JNI shim.

| # | class | method + descriptor | behaviour in Java |
|---|---|---|---|
| 1 | Sandstorm | `sendAppToBackground()V` | `mThis.moveTaskToBack(true)` |
| 2 | Sandstorm | `getHostName()[B` | `(Build.MODEL + "_" + Build.PRODUCT).getBytes()` — device id for network |
| 3 | Sandstorm | `Exit()V` | clears `mThis`/`mGLView`, `System.exit(0)` |
| 4 | Sandstorm | `sendUnlockMessage()V` | builds `deviceId, softwareVersion, line1Number, networkOperator` and calls `sendSMS(line1, msg)` (premium-SMS unlock) |
| 5 | Sandstorm | `openBrowser()V` | `ACTION_VIEW` to `http://ingameads.gameloft.com/redir/?from=H003&op=TRBY&game_type=DM&lg=EN&ver=2.1` |
| 6 | Sandstorm | `useAtc()I` | returns `mbUseATC` (1 if `Build.MANUFACTURER` contains "htc") |
| 7 | Sandstorm | `IsDemo()I` | 1 if `LicenseManagement.isDemo()` (i.e. `!isUnlocked`), else 0 |
| 8 | Sandstorm | `LaunchBilling()V` | `startActivityForResult(AndroidBilling, 1001)`, stops installer sounds |
| 9 | Sandstorm | `ReleaseBillingContext()V` | `LicenseManagement.release(); SUtils.release()` |
| 10 | Sandstorm | `IsDoubleOption()I` | `ServerInfo.suportDoubleOption() ? 1 : 0` (billing UI choice) |
| 11 | Sandstorm | `GetDoubleOptionText1()[B` | `ServerInfo.getMenuGamePriceFmt().getBytes()` |
| 12 | Sandstorm | `GetDoubleOptionText2()[B` | `ServerInfo.getMenuDoubleOptionString().getBytes()` |
| 13 | Sandstorm | `GetDoubleOptionText3()[B` | `ServerInfo.getMenuDoubleOptionString_2().getBytes()` |
| 14 | Sandstorm | `OpenGLive(I)V` | opens `GLiveMain` activity (WebView store) with `language=i`, `gginame="23872"`, `FLAG_ACTIVITY_NEW_TASK` |
| 15 | Sandstorm | `NotifyTrophy(I)V` | reads `androidTrophy.dat`, `number_trophy[i]=value`, rewrites the file |
| 16 | GLMediaPlayer | `isSoundLoaded(II)I` | `-1` = loaded, `0` = not loaded (checks `mSoundSource[id]`/session) |
| 17 | GLMediaPlayer | `isMusicLoaded(I)I` | `-1` = loaded, `0` = idle/error/stopped state |
| 18 | GLMediaPlayer | `unloadSound(II)V` | `SoundPool.unload(mSoundSource[id])`, slot = -1 |
| 19 | GLMediaPlayer | `unloadMusic(I)V` | `MediaPlayer.release()`, slot = null, state = END |
| 20 | GLMediaPlayer | `loadSound(I)V` | if session && slot<0: `mSoundSource[id] = SoundPool.load(mSoundFile[id]+".ogg", 1)`; type = SFX |
| 21 | GLMediaPlayer | `loadMusic(I)V` | `MediaPlayer.setDataSource(mSoundFile[id]+".ogg"); prepare()`; state = PREPARED, type = MUSIC |
| 22 | GLMediaPlayer | `getSoundReady(I)I` | round-robin instance: `(mSoundInstanceReady[id]+1) % mInstanceMAX`, stored and returned |
| 23 | GLMediaPlayer | `registerSoundFile(ILjava/lang/String;)V` | if `mSoundFile[id]==null`, store path truncated at the **first '.'** (extension removed); later `+".ogg"` on playback |
| 24 | GLMediaPlayer | `playSound(IFF)V` | `loadSound(id)`, pick ready instance, `stop()`, `play(volume)`, `setPitch(pitch)` |
| 25 | GLMediaPlayer | `playSoundAsync(IF)V` | `AsyncPlayer.play(ctx, Uri.fromFile(mSoundFile[id]+".ogg"), false, 3)` (stream type 3) |
| 26 | GLMediaPlayer | `playMusic(IFI)V` | `loadMusic(id)`, pause if a logo movie is playing, `setVolume(v,v)`, `setLooping(true)`, `start()` |
| 27 | GLMediaPlayer | `pauseSound(I)V` | `SoundInstance.pause()` on all instances of that id |
| 28 | GLMediaPlayer | `pauseMusic(I)V` | `MediaPlayer.pause()`, state = PAUSED |
| 29 | GLMediaPlayer | `resumeSound(I)V` | `SoundInstance.resume()` on all instances |
| 30 | GLMediaPlayer | `resumeMusic(I)V` | **empty body** (`return-void`) |
| 31 | GLMediaPlayer | `pauseAllSound()V` | `pauseAllSFX() + pauseAllMusic()` |
| 32 | GLMediaPlayer | `resumeAllSound()V` | `resumeAllSFX() + resumeAllMusic()` |
| 33 | GLMediaPlayer | `stopSound(I)V` | `SoundInstance.stop()` on all instances |
| 34 | GLMediaPlayer | `stopMusic(I)V` | `MediaPlayer.stop()`, state = STOPPED |
| 35 | GLMediaPlayer | `setVolume(F)V` | sets volume on every `SoundInstance` |
| 36 | GLMediaPlayer | `setVolumeMusic(F)V` | `MediaPlayer.setVolume(v,v)` for every music slot |
| 37 | GLMediaPlayer | `resetSound(I)V` | resets music state and `seekTo(0)` |
| 38 | GLMediaPlayer | `setPitch(IIF)V` | `SoundInstance.setPitch(pitch)`; `id` selects source, second int instance |
| 39 | GLMediaPlayer | `stopAllSounds()V` | `stopAllSFX() + stopAllMusic()` |
| 40 | GLMediaPlayer | `stopAllSFX()V` | stops every `SoundInstance` |
| 41 | GLMediaPlayer | `stopAllMusic()V` | `stopMusic(i)` for every slot |
| 42 | GLMediaPlayer | `destroySoundPool()V` | stops all, `SoundPool.release()`, `m_bAudioSession=false` |
| 43 | GLMediaPlayer | `initSoundPoolArray()V` | creates `SoundPool(5,3,0)`, fills sources with -1, `m_bAudioSession=true` |
| 44 | GLMediaPlayer | `loadMovie(Ljava/lang/String;)V` | starts `MyVideoView` with `/sdcard/gameloft/games/sandstorm/<name>` (`video_name` extra); sets `VideoLogoPlaying` |
| 45 | GLMediaPlayer | `isMediaPlaying(I)Z` | `MediaPlayer.isPlaying()` (false if slot null/state ERROR, true on exception) |
| 46 | GLMediaPlayer | `isSoundPlaying(I)Z` | instance state/`mEndTime` still in the future |
| 47 | GLMediaPlayer | `stopVoice(I)V` | `AsyncPlayer.stop()` |
| 48 | GLMediaPlayer | `getVoiceDuration(I)I` | `mSoundDuration[id]` |
| 49 | GLMediaPlayer | `resume()V` | re-creates the SoundPool, reloads music and suspended sounds saved by `suspend()`, restores positions |
| 50 | GLMediaPlayer | `openCamera()V` | `startActivity` of `com.android.camera/.Camera` |
| 51 | GLResLoader | `getResourceFull(Ljava/lang/String;)[B` | path normalisation, then 1) `res/drawable` id `"res_"+<base>` via `Resources.getIdentifier`, 2) assets, 3) file `/sdcard/gameloft/games/sandstorm/<path>` |
| 52 | GLResLoader | `getResourceBytes(Ljava/lang/String;II)[B` | same lookup, `skip(offset)` then read `len` bytes |
| 53 | GLResLoader | `getResourceLength(Ljava/lang/String;)I` | same lookup, returns `available()` |
| 54 | GLResLoader | `getSoundRaw(I)[B` | `openRawResource(0x7F04000A + i)` (APK `res/raw/raw_*.ogg`) |
| 55 | GLResLoader | `getResourceLengthSoundRaw(I)I` | `available()` of `openRawResource(0x7F04000A + i)` |

Notes:

* The `.so` table’s signature strings are link-time merged, which is why only one
  `()V`, `()I`, `(F)V` … appears; the descriptors above come from the DEX and
  match every signature hint that *is* in the table.
* `GLMediaPlayer.suspend()` (not an engine callback) is called from
  `SandstormGLSurfaceView.onWindowFocusChanged(false)`; `resume()` has **no Java
  caller** — only the engine calls it.
* `GLMediaPlayer` has no R.raw sound table for game audio: ids are mapped by the
  engine through `registerSoundFile(id, path)`, and the Java side appends
  `".ogg"`. Only the *installer* sounds use `R.raw` (`loadInstallerSound`,
  `loadInstallerMusic`, `GLResLoader.getSoundRaw`).
* `GLMediaPlayer.update()` is an empty method (`return-void`) in 3.4.2.
* `prepareSoundFile`/`restoreSoundFile` rename `<base>.glsnd` ↔ `<base>.ogg`
  but have **no callers** in this build.

---

## 4. Startup peculiarities

### Manifest (decoded)

```
package      com.gameloft.android.GAND.GloftMCHP
versionCode  342          versionName 3.4.2
uses-sdk     minSdkVersion 5
launcher     .GameInstaller  (MAIN + LAUNCHER)   <-- NOT .Sandstorm
activities   .MyVideoView  .GameInstaller  .GLiveMain  .IGP  .Sandstorm  .Billing.AndroidBilling
receiver     .Billing.SmsReceiver  (android.provider.Telephony.SMS_RECEIVED)
```
* `.IGP` is declared in the manifest but **has no class in classes.dex**
  (114 classes, no `IGP`). Launching it would crash; harmless otherwise.
* `.Sandstorm` has `launchMode=2` (singleTask), `screenOrientation=0`
  (landscape), `configChanges=0x3FFFFF7F` (handles orientation/keyboard
  itself), `finishOnTaskLaunch`/`clearTaskOnLaunch=true`.
* Permissions: `RESTART_PACKAGES`, `INTERNET`, `WRITE_EXTERNAL_STORAGE`,
  `ACCESS_WIFI_STATE`, `CHANGE_WIFI_STATE`, `ACCESS_NETWORK_STATE`,
  `CHANGE_NETWORK_STATE`, `WAKE_LOCK`, `READ_PHONE_STATE` (twice), `SEND_SMS`,
  `RECEIVE_SMS`, `WRITE_SMS`, `READ_SMS`, `VIBRATE`.

### Installer / data download

`GameInstaller` is the real entry point: a threaded state machine
(`run()` sets `mState = STATE_LANGUAGE_SELECTION(4)` and loops `paint()/update()`
every 40 ms until `STATE_FINALIZE(10)`), with states for SD check, file
validation, WiFi/3G, download, piracy error and language selection.
`GameInstaller.<clinit>` sets:

```
DATA_PATH    = "/sdcard/gameloft/games/sandstorm/"
SOUNDS_PATH  = DATA_PATH + "sfx/"
SERVER_URL   = ""            (empty!)
SERVER_RESOURCE / _HTC = ""  (then filled in onCreate)
```

`onCreate` reads **`res/raw/datalink.txt`** through
`GLResLoader.getRawResource(R.raw.datalink)` and splits it on `?`:

```
SERVER_RESOURCE     = http://dl.gameloft.com/hdplus/android/sandstorm_demo/d700/ml/3.4.2/Sandstorm_Android_Samsung_i400_GAND_TNB_ML_342.zip
SERVER_RESOURCE_HTC = http://dl.gameloft.com/hdplus/android/sandstorm_demo/htc/ml/3.4.2/Sandstorm_Android_GAND_TNB_ML_342_htc.zip
```

So the 5.2 MB APK is a **download stub** (`sandstorm_demo`, TNB = try-n-buy):
only installer UI (`res/raw/interface_menu*`, fonts, logo, 3 small ogg files,
`res/drawable*`) ships in the APK; the game data is fetched from
`dl.gameloft.com` into `/sdcard/gameloft/games/sandstorm/`.
`GameInstaller.run()` launches the game with
`Intent().setClassName(getPackageName(), "com.gameloft.android.GAND.GloftMCHP.Sandstorm")`,
then `restartPackage("com.gameloft.game.launcher")`, `finish()` — or
`System.exit(0)` when validation failed / user declined.
The declared `GAME_PACKAGE` / `GAME_ACTIVITY` constants (`NO_RESPONSE_FROM_ATT`,
`NO_SP`) are dead code.

### Licence / DRM

* `LicenseManagement` is preference-based: `isUnlocked()` reads
  `PREFERENCES_GAME_UNLOCKED == 1`; `isDemo()` = `!isUnlocked()`.
* `Sandstorm.onCreate` only runs the server/billing profile path when **not**
  demo and `LicenseManagement.ValidateGame()` succeeds. `ValidateGame()` creates
  `billing.Device` + `billing.XPlayer`, sends a validation request and polls
  `handleValidationRequest()` every 50 ms in an **unbounded loop**; success means
  the error string is "THIS IS A FULL VERSION PREVIOUSLY BILLED", then
  `saveUnlockGame()`.
* SMS unlock: `Sandstorm.sendUnlockMessage()` sends device id / software version /
  line number / network operator to the phone's own number;
  `SmsReceiver.onReceive` shows a toast and calls
  `Sandstorm.nativeSmsUnlockerEnd()`.
* `GameInstaller.isValidLicense()` reads the encrypted
  `/data/data/com.gameloft.android.GAND.GloftMCHP/drwmfl.bin` with
  `utils.EncryptFile` and compares against `TelephonyManager.getDeviceId()`;
  `RMS_FREE_FIlE = /data/data/.../armdkf.bin`, `RMS_LICENSE_FILE = …/drwmfl.bin`.
* `res/raw/serialkey.txt` exists (`"0pi1BWRHyAy"`, 11 bytes) but no string or
  code path in the DEX references it; `res/raw/carrierhttp.xml`/`carriersms.xml`
  are billing profile data.

For a port these are all irrelevant: force `isDemo()=1` (or answer `IsDemo()->0`
and never call `ValidateGame`), stub billing/SMS/Gameloft-Live.

### Paths / assets

* Java and engine agree on `/sdcard/gameloft/games/sandstorm/` (lowercase in the
  engine and in `GLResLoader`/`GLMediaPlayer`, `"/Gameloft/games/sandstorm"` with
  a capital G in `Sandstorm.createNomedia()`/`readFromFile()`/`NotifyTrophy` —
  works on FAT, matters on a case-sensitive port: use the lowercase name).
* Sound files are `"<base>.ogg"` on that path; the engine’s `registerSoundFile`
  callback supplies `<base>` (Java strips the extension with `indexOf('.')`).
* Trophy file: `<external storage>/Gameloft/games/sandstorm/androidTrophy.dat`,
  a flat list of decimal ints, one per line (100 entries).
* `GLResLoader.getResourceFull` first tries an APK `drawable` named
  `"res_"+basename` (there are none with that prefix in this APK), then
  **assets/** (the APK has **no `assets/` directory at all**), then the SD path.
  So in practice every resource comes from the SD data directory.

### Engine expectations

* The only Java classes the engine caches (`mClass…` symbols) are
  **Sandstorm**, **GLMediaPlayer**, **GLResLoader**.  `SandstormRenderer` and
  `SandstormGLSurfaceView` are never referenced through JNI, only their natives.
* `Sandstorm_nativeInit` performs the whole `FindClass`/`GetStaticMethodID`
  cache, including `GLMediaPlayer` and `GLResLoader`; it must therefore run after
  those classes exist and before any callback.
* `GLResLoader.init()` passes **0** to `nativeInit(int)` (the only call site);
  the argument is a mode/reserved value.
* `nativeGetTotalSounds`/`…OfSameInstance` are queried **before**
  `GLMediaPlayer_nativeInit()`; they return the array sizes used by the Java
  audio tables.

---

## 5. What the C port must provide

1. **Five stub Java classes** (or their equivalent in the runtime's class table):
   `Sandstorm`, `SandstormRenderer`, `SandstormGLSurfaceView`, `GLMediaPlayer`,
   `GLResLoader` — see `runtime/source/jni_core.c` and MC2BP_NX
   `source/mc2_jni.c` (`port_jni_invoke`) for the dispatch mechanism.
2. **The 55 engine→Java callbacks** from §3.  Sandstorm's are trivial
   (`Exit` → exit, `sendAppToBackground` → shell suspend, `getHostName` → fixed
   device string, `useAtc` → 0, `IsDemo` → 0/1, billing/Live/camera no-ops).
   `GLResLoader`'s callbacks must read files from the SD data root.  The
   `GLMediaPlayer` callbacks are the audio API: implement them over
   stb_vorbis/audout or stub them consistently (loaded = -1, not loaded = 0).
3. **The 23 native entry points** from §1 are engine exports: the port's stub
   methods must call them in exactly the boot order of §2.3 — in particular
   `nativeGetJNIEnv()` first, `GLResLoader_nativeInit(0)`,
   `GLMediaPlayer_nativeInit()` (after the two `nativeGetTotalSounds*` queries),
   `Sandstorm_nativeInit()`, then
   `SandstormRenderer_nativeInit(keyboard, 1, width, height, lang)`.
4. **A GLSurfaceView-equivalent** that guarantees `onSizeChanged` runs before
   `onSurfaceCreated` continues (otherwise the engine waits forever on
   `mDevice_W/H == -1`), calls `nativeResize(w,h)` on resize, `nativeRender()`
   per frame (the Java side caps at 25 FPS with `Thread.sleep`), and
   `nativeDestroy()` when the surface is lost.
5. **Lifecycle glue**: `onPause` = wait `nativeCanInterrupt()==0`, destroy
   surface, stop sounds, background; `onResume` = recreate surface (reboot
   sequence), sensors; focus loss = `GLMediaPlayer.suspend()`
   + `GLSurfaceView.nativePause()`, focus gain = `nativeResume()`;
   touch/key/accelerometer → the four input natives.
6. **Not needed**: `GameInstaller`, `InstallerView`, `GLiveMain`, `MyVideoView`,
   `Billing.*`, `SmsReceiver`, `R.*`, `ASprite`, all `android.*` emulation used
   only by the installer/UI.  Skip the download, licence and SMS paths entirely.
7. **Data**: expect `/sdcard/gameloft/games/sandstorm/` (the port can map it to
   its own root) with `.ogg` sounds, `sfx/`, `.glsnd` originals and
   `androidTrophy.dat`.  No assets, no APK-embedded game data.

---

## 6. Using the parser

```
python tools/dex_mc1.py stats
python tools/dex_mc1.py classes --filter GloftMCHP
python tools/dex_mc1.py class  com.gameloft.android.GAND.GloftMCHP.Sandstorm --method onSurfaceCreated
python tools/dex_mc1.py natives
python tools/dex_mc1.py calls  com.gameloft.android.GAND.GloftMCHP.SandstormRenderer.onSurfaceCreated
python tools/dex_mc1.py callers com.gameloft.android.GAND.GloftMCHP.Sandstorm.nativeInit
python tools/dex_mc1.py manifest
python tools/dex_mc1.py strings 'sdcard'
```
Input defaults to `Modern-Combat-Sandstorm-HD.apk` in the repo root (or use
`--apk FILE` / `--dex classes.dex`).  Decoding is exact (all branch targets
resolve, payloads skipped), except that argument data-flow is not reconstructed —
read the preceding `const`/`sget` instructions with `--method`.
