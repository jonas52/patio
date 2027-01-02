// SPDX-License-Identifier: GPL-3.0-only
// Patio : table de mixage pour plusieurs enceintes. macOS 14.4 ou plus récent.
// Réseau : rien par défaut. Seulement si on les active : la recherche des pochettes (serveurs d'Apple)
// et la télécommande (Wi-Fi local, code secret). Aucun fichier écrit, sauf les préférences.
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Cocoa/Cocoa.h>
#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreImage/CoreImage.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <WebKit/WebKit.h>
#include <ctype.h>
#include <ifaddrs.h>
#include <net/if.h>
#include "engine.h"
#include "remote.h"

// --- Petits outils Core Audio
static AudioObjectPropertyAddress addr(AudioObjectPropertySelector sel, AudioObjectPropertyScope scope) {
  AudioObjectPropertyAddress a = {sel, scope, kAudioObjectPropertyElementMain};
  return a;
}
static BOOL getProp(AudioObjectID o, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope,
                    UInt32 size, void *out) {
  AudioObjectPropertyAddress a = addr(sel, scope);
  return AudioObjectGetPropertyData(o, &a, 0, NULL, &size, out) == noErr;
}
static UInt32 getU32(AudioObjectID o, AudioObjectPropertySelector sel) {
  UInt32 v = 0;
  getProp(o, sel, kAudioObjectPropertyScopeGlobal, sizeof v, &v);
  return v;
}
static double getRate(AudioObjectID o) {
  Float64 v = 0;
  getProp(o, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, sizeof v, &v);
  return v > 7000 ? v : 48000;
}
static NSString *getStr(AudioObjectID o, AudioObjectPropertySelector sel) {
  CFStringRef s = NULL;
  if (!getProp(o, sel, kAudioObjectPropertyScopeGlobal, sizeof s, &s) || !s)
    return @"";
  return (__bridge_transfer NSString *)s;
}
static NSArray<NSNumber *> *getList(AudioObjectPropertySelector sel) {
  AudioObjectPropertyAddress a = addr(sel, kAudioObjectPropertyScopeGlobal);
  UInt32 size = 0;
  NSMutableArray *r = [NSMutableArray array];
  if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size) != noErr || !size)
    return r;
  AudioObjectID *ids = calloc(1, size);
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, ids) == noErr)
    for (UInt32 i = 0; i < size / sizeof *ids; i++)
      [r addObject:@(ids[i])];
  free(ids);
  return r;
}
static UInt32 channels(AudioObjectID dev, AudioObjectPropertyScope scope) {
  AudioObjectPropertyAddress a = addr(kAudioDevicePropertyStreamConfiguration, scope);
  UInt32 size = 0, n = 0;
  if (AudioObjectGetPropertyDataSize(dev, &a, 0, NULL, &size) != noErr || size < sizeof(UInt32))
    return 0;
  AudioBufferList *l = calloc(1, size + sizeof(AudioBufferList));
  if (AudioObjectGetPropertyData(dev, &a, 0, NULL, &size, l) == noErr)
    for (UInt32 i = 0; i < l->mNumberBuffers; i++)
      n += l->mBuffers[i].mNumberChannels;
  free(l);
  return n;
}
// Volume principal d'un appareil, celui que règlent les touches du clavier
static const AudioObjectPropertySelector kMainVolume = 'vmvc';
static BOOL setProp(AudioObjectID o, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope,
                    UInt32 size, const void *v) {
  AudioObjectPropertyAddress a = addr(sel, scope);
  Boolean ok = 0;
  return AudioObjectIsPropertySettable(o, &a, &ok) == noErr && ok &&
         AudioObjectSetPropertyData(o, &a, 0, NULL, size, v) == noErr;
}
static float mainVolume(AudioObjectID o) {
  Float32 v = -1;
  return getProp(o, kMainVolume, kAudioObjectPropertyScopeOutput, sizeof v, &v) ? v : -1;
}
static BOOL isMuted(AudioObjectID o) {
  UInt32 v = 0;
  return getProp(o, kAudioDevicePropertyMute, kAudioObjectPropertyScopeOutput, sizeof v, &v) && v;
}
static void setMuted(AudioObjectID o, BOOL on) {
  UInt32 v = on ? 1 : 0;
  setProp(o, kAudioDevicePropertyMute, kAudioObjectPropertyScopeOutput, sizeof v, &v);
}
static double hostSec(const AudioTimeStamp *t) {
  return t && (t->mFlags & kAudioTimeStampHostTimeValid) ? AudioConvertHostTimeToNanos(t->mHostTime) * 1e-9
                                                         : nowSec();
}
static double clean(double v) {
  return isfinite(v) ? v : 0;
}

// --- Fonctions appelées par le système audio
static OSStatus outProc(AudioObjectID dev, const AudioTimeStamp *now, const AudioBufferList *in,
                        const AudioTimeStamp *inT, AudioBufferList *out, const AudioTimeStamp *outT,
                        void *ctx) {
  Speaker *s = ctx;
  if (!out || !out->mNumberBuffers || !out->mBuffers[0].mNumberChannels)
    return noErr;
  UInt32 total = 0;
  for (UInt32 b = 0; b < out->mNumberBuffers; b++)
    total += out->mBuffers[b].mNumberChannels;
  int frames = (int)(out->mBuffers[0].mDataByteSize / sizeof(float) / out->mBuffers[0].mNumberChannels);
  for (int done = 0; done < frames;) {
    int n = frames - done > 4096 ? 4096 : frames - done;
    speakerRender(s, s->tl, s->tr, n);
    UInt32 c = 0;
    for (UInt32 b = 0; b < out->mNumberBuffers; b++) {
      UInt32 ch = out->mBuffers[b].mNumberChannels;
      float *p = out->mBuffers[b].mData;
      for (UInt32 k = 0; k < ch; k++, c++) {
        if (!p)
          continue;
        for (int i = 0; i < n; i++)
          p[(done + i) * ch + k] = total == 1 ? (s->tl[i] + s->tr[i]) * .5f
                                   : c == 0   ? s->tl[i]
                                   : c == 1   ? s->tr[i]
                                              : 0;
      }
    }
    done += n;
  }
  return noErr;
}
typedef struct {
  Deck *deck;
  _Atomic unsigned calls;
  AF peak;
} TapCtx;
static OSStatus tapProc(AudioObjectID dev, const AudioTimeStamp *now, const AudioBufferList *in,
                        const AudioTimeStamp *inT, AudioBufferList *out, const AudioTimeStamp *outT,
                        void *ctx) {
  TapCtx *t = ctx;
  if (out)
    for (UInt32 b = 0; b < out->mNumberBuffers; b++)
      if (out->mBuffers[b].mData)
        memset(out->mBuffers[b].mData, 0, out->mBuffers[b].mDataByteSize);
  if (!in || !in->mNumberBuffers)
    return noErr;
  const AudioBuffer *b = &in->mBuffers[in->mNumberBuffers - 1];
  UInt32 ch = b->mNumberChannels;
  if (!b->mData || !ch)
    return noErr;
  int n = (int)(b->mDataByteSize / sizeof(float) / ch);
  const float *l = b->mData, *r = ch > 1 ? l + 1 : l;
  if (ch == 1 && in->mNumberBuffers > 1 && in->mBuffers[in->mNumberBuffers - 2].mData)
    l = in->mBuffers[in->mNumberBuffers - 2].mData;
  float pk = t->peak;
  for (int i = 0; i < n; i++)
    pk = fmaxf(pk, fabsf(l[i * ch]));
  t->peak = pk;
  atomic_fetch_add(&t->calls, 1);
  if (n > 0 && n < 32768)
    deckPushLive(t->deck, l, r, (int)ch, n, hostSec(inT));
  return noErr;
}
static OSStatus micProc(AudioObjectID dev, const AudioTimeStamp *now, const AudioBufferList *in,
                        const AudioTimeStamp *inT, AudioBufferList *out, const AudioTimeStamp *outT,
                        void *ctx) {
  if (!in || !in->mNumberBuffers || !in->mBuffers[0].mData || !in->mBuffers[0].mNumberChannels)
    return noErr;
  UInt32 ch = in->mBuffers[0].mNumberChannels;
  micPush(ctx, in->mBuffers[0].mData, (int)ch, (int)(in->mBuffers[0].mDataByteSize / sizeof(float) / ch),
          hostSec(inT));
  return noErr;
}

// --- Une sortie audio
@interface Out : NSObject
@property AudioObjectID dev;
@property(copy) NSString *uid, *name, *kind;
@property Speaker *sp;
@property AudioDeviceIOProcID proc;
@end
@implementation Out
@end

// --- Le son d'une app, amené sur une platine
@interface Tap : NSObject {
 @public
  TapCtx ctx;
  AudioObjectID tap, agg;
  AudioDeviceIOProcID proc;
  double born, heard;
  BOOL withOutput;
  int tries;
}
@property(copy) NSString *app;
@property(copy) NSArray<NSNumber *> *procs;
@end
@implementation Tap
@end

static NSString *kState = @"etat", *kCode = @"code-telecommande";

@interface App : NSObject <NSApplicationDelegate, WKScriptMessageHandler, WKNavigationDelegate>
- (void)command:(NSString *)what value:(double)v index:(int)i;
@end
@implementation App {
  NSWindow *_win;
  WKWebView *_web;
  Engine *_eng;
  NSMutableDictionary<NSString *, Out *> *_outs;
  NSMutableArray<NSString *> *_order;
  Tap *_taps[2];
  NSTimer *_fast, *_slow;
  BOOL _ready, _syncing, _pending, _warned;
  NSArray *_apps;
  id<NSObject> _activity;
  AudioObjectPropertyListenerBlock _listener;
  dispatch_queue_t _mediaQ;
  BOOL _mediaBusy, _net, _batBusy;
  double _mediaNext, _batNext;
  NSString *_key;
  NSStatusItem *_item;
  NSMenuItem *_mTitle, *_mPlay, *_mNext, *_mPrev;
  NSSlider *_mVol;
  NSTimer *_keyTimer;
  AudioObjectID _kDev, _kOldDef;
  float _kVol, _kOldVol;
  BOOL _kMute, _kOldMute;
  Remote *_rem;
  NSString *_remIP;
  NSData *_icon;
  NSDictionary *_note;  // annonce envoyée par Musique à chaque changement
}

- (void)send:(NSString *)name with:(NSDictionary *)d {
  if (!_ready)
    return;
  NSData *j = [NSJSONSerialization dataWithJSONObject:d options:0 error:nil];
  if (!j)
    return;
  NSString *s = [[NSString alloc] initWithData:j encoding:NSUTF8StringEncoding];
  [_web evaluateJavaScript:[NSString stringWithFormat:@"on('%@',%@)", name, s] completionHandler:nil];
}
- (void)error:(NSString *)big detail:(NSString *)small {
  [self send:@"error" with:@{@"big" : big, @"small" : small}];
}

// --- Sorties
- (NSString *)kindOf:(AudioObjectID)dev {
  switch (getU32(dev, kAudioDevicePropertyTransportType)) {
    case kAudioDeviceTransportTypeBluetooth:
    case kAudioDeviceTransportTypeBluetoothLE:
      return @"bt";
    case kAudioDeviceTransportTypeBuiltIn:
      return @"interne";
    case kAudioDeviceTransportTypeVirtual:
    case kAudioDeviceTransportTypeAggregate:
    case kAudioDeviceTransportTypeAutoAggregate:
      return @"virtuel";
    default:
      return @"autre";
  }
}
- (void)refreshOuts {
  if (_syncing) {
    _pending = YES;
    return;
  }
  NSMutableSet *seen = [NSMutableSet set];
  for (NSNumber *n in getList(kAudioHardwarePropertyDevices)) {
    AudioObjectID dev = n.unsignedIntValue;
    if (!channels(dev, kAudioObjectPropertyScopeOutput))
      continue;
    NSString *uid = getStr(dev, kAudioDevicePropertyDeviceUID);
    if (!uid.length || [uid hasPrefix:@"patio."] || [seen containsObject:uid])
      continue;
    [seen addObject:uid];
    Out *o = _outs[uid];
    if (o && o.dev != dev) {
      [self stop:o];
      o.dev = dev;
    }
    if (!o) {
      o = [Out new];
      o.dev = dev;
      o.uid = uid;
      o.kind = [self kindOf:dev];
      _outs[uid] = o;
      [_order addObject:uid];
    }
    NSString *name = getStr(dev, kAudioObjectPropertyName);
    o.name = name.length ? name : @"Sortie audio";
  }
  for (NSString *uid in _outs.allKeys)
    if (![seen containsObject:uid]) {
      [self stop:_outs[uid]];
      [_outs removeObjectForKey:uid];
      [_order removeObject:uid];
    }
}
- (NSArray *)outList {
  NSMutableArray *r = [NSMutableArray array];
  for (NSString *k in @[ @"bt", @"autre", @"interne", @"virtuel" ])
    for (NSString *uid in _order) {
      Out *o = _outs[uid];
      if ([o.kind isEqualToString:k])
        [r addObject:@{@"uid" : o.uid, @"name" : o.name, @"kind" : o.kind, @"on" : o.sp ? @YES : @NO}];
    }
  return r;
}
- (void)start:(Out *)o {
  if (!o || o.sp)
    return;
  Speaker *s = speakerNew(getRate(o.dev));
  AudioDeviceIOProcID p = NULL;
  OSStatus e = AudioDeviceCreateIOProcID(o.dev, outProc, s, &p);
  if (e == noErr) {
    engineAdd(_eng, s);
    e = AudioDeviceStart(o.dev, p);
    if (e != noErr) {
      engineRemove(_eng, s);
      AudioDeviceDestroyIOProcID(o.dev, p);
    }
  }
  if (e != noErr) {
    speakerFree(s);
    [self error:[NSString stringWithFormat:@"Impossible d'ouvrir « %@ »", o.name]
         detail:[NSString stringWithFormat:@"Éteins-la, rallume-la, puis réessaie. (code %d)", (int)e]];
    return;
  }
  o.sp = s;
  o.proc = p;
}
- (void)stop:(Out *)o {
  if (!o.sp)
    return;
  AudioDeviceStop(o.dev, o.proc);
  AudioDeviceDestroyIOProcID(o.dev, o.proc);
  engineRemove(_eng, o.sp);
  Speaker *s = o.sp;
  o.sp = NULL;
  o.proc = NULL;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
    speakerFree(s);
  });
}

// --- Son des apps
- (AudioObjectID)selfProcess {
  pid_t pid = getpid();
  AudioObjectID o = kAudioObjectUnknown;
  UInt32 size = sizeof o;
  AudioObjectPropertyAddress a =
      addr(kAudioHardwarePropertyTranslatePIDToProcessObject, kAudioObjectPropertyScopeGlobal);
  AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, sizeof pid, &pid, &size, &o);
  return o;
}
- (NSArray<NSNumber *> *)processesOf:(NSString *)app {
  NSMutableArray *r = [NSMutableArray array];
  for (NSNumber *n in getList(kAudioHardwarePropertyProcessObjectList)) {
    NSString *b = getStr(n.unsignedIntValue, kAudioProcessPropertyBundleID);
    if ([b isEqualToString:app] || [b hasPrefix:[app stringByAppendingString:@"."]])
      [r addObject:n];
  }
  return [r sortedArrayUsingSelector:@selector(compare:)];
}
- (void)closeTap:(Tap *)t {
  if (t->proc) {
    AudioDeviceStop(t->agg, t->proc);
    AudioDeviceDestroyIOProcID(t->agg, t->proc);
    t->proc = NULL;
  }
  if (t->agg) {
    AudioHardwareDestroyAggregateDevice(t->agg);
    t->agg = kAudioObjectUnknown;
  }
  if (t->tap) {
    AudioHardwareDestroyProcessTap(t->tap);
    t->tap = kAudioObjectUnknown;
  }
  // Garde la mémoire le temps du dernier appel audio
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
    (void)t;
  });
}
- (void)openTap:(Tap *)t {
  [self closeTap:t];
  BOOL all = [t.app isEqualToString:@"*"];
  AudioObjectID me = [self selfProcess];
  t.procs = all ? @[] : [self processesOf:t.app];
  t->born = t->heard = nowSec();
  t->ctx.calls = 0;
  t->ctx.peak = 0;
  if (!all && !t.procs.count)
    return;  // l'app n'est pas encore ouverte : on réessaie chaque seconde
  CATapDescription *d =
      all ? [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:me ? @[ @(me) ] : @[]]
          : [[CATapDescription alloc] initStereoMixdownOfProcesses:t.procs];
  d.name = @"Patio";
  [d setPrivate:YES];
  d.muteBehavior = CATapMutedWhenTapped;  // le son ne sort plus que par les enceintes choisies
  OSStatus e = AudioHardwareCreateProcessTap(d, &t->tap);
  if (e == noErr) {
    NSMutableDictionary *a = [@{
      @kAudioAggregateDeviceNameKey : @"Patio",
      @kAudioAggregateDeviceUIDKey : [@"patio." stringByAppendingString:NSUUID.UUID.UUIDString],
      @kAudioAggregateDeviceIsPrivateKey : @YES,
      @kAudioAggregateDeviceIsStackedKey : @NO,
      @kAudioAggregateDeviceTapAutoStartKey : @YES,
      @kAudioAggregateDeviceTapListKey :
          @[ @{@kAudioSubTapUIDKey : d.UUID.UUIDString, @kAudioSubTapDriftCompensationKey : @YES} ],
    } mutableCopy];
    NSString *base = t->withOutput ? [self builtInOutput] : nil;
    if (base) {
      a[@kAudioAggregateDeviceMainSubDeviceKey] = base;
      a[@kAudioAggregateDeviceSubDeviceListKey] = @[ @{@kAudioSubDeviceUIDKey : base} ];
    }
    e = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)a, &t->agg);
  }
  if (e == noErr) {
    AudioStreamBasicDescription f = {0};
    if (getProp(t->tap, kAudioTapPropertyFormat, kAudioObjectPropertyScopeGlobal, sizeof f, &f) &&
        f.mSampleRate > 7000)
      t->ctx.deck->live->rate = (float)f.mSampleRate;
    e = AudioDeviceCreateIOProcID(t->agg, tapProc, &t->ctx, &t->proc);
  }
  if (e == noErr)
    e = AudioDeviceStart(t->agg, t->proc);
  if (e != noErr) {
    [self closeTap:t];
    [self error:@"Je ne peux pas capter cette app"
         detail:[NSString
                    stringWithFormat:@"Réglages Système > Confidentialité et sécurité > Enregistrement de "
                                     @"l'écran et de l'audio système : autorise Patio. (code %d)",
                                     (int)e]];
  }
}
- (NSString *)builtInOutput {
  for (NSString *uid in _order)
    if ([_outs[uid].kind isEqualToString:@"interne"])
      return uid;
  AudioObjectID dev = getU32(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice);
  NSString *uid = dev ? getStr(dev, kAudioDevicePropertyDeviceUID) : @"";
  return uid.length ? uid : nil;
}
- (void)setDeck:(int)d mode:(int)mode pcm:(int16_t *)pcm frames:(int64_t)frames {
  pthread_mutex_lock(&_eng->mu);
  Deck *k = &_eng->deck[d];
  int16_t *old = k->pcm;
  k->mode = mode;
  k->pcm = pcm;
  k->frames = frames;
  k->pos = 0;
  k->playing = false;
  k->pg = 0;
  k->live->on = false;
  k->live->rd = (double)k->live->w;
  pthread_mutex_unlock(&_eng->mu);
  free(old);
}
- (void)source:(int)d app:(NSString *)app {
  if (_taps[d]) {
    [self closeTap:_taps[d]];
    _taps[d] = nil;
  }
  [self setDeck:d mode:app.length ? D_LIVE : D_NONE pcm:NULL frames:0];
  if (d == 0) {
    _key = nil;
    _mediaNext = 0;
  }
  if (app.length) {
    Tap *t = [Tap new];
    t.app = app;
    t->ctx.deck = &_eng->deck[d];
    _taps[d] = t;
    [self openTap:t];
  }
  [self send:@"deck" with:@{@"d" : @(d), @"mode" : app.length ? @"live" : @"none"}];
}
- (void)watchTaps {
  double now = nowSec();
  for (int d = 0; d < 2; d++) {
    Tap *t = _taps[d];
    if (!t)
      continue;
    BOOL all = [t.app isEqualToString:@"*"];
    if (!all && ![[self processesOf:t.app] isEqualToArray:t.procs]) {
      [self openTap:t];
      continue;
    }
    if (!t->proc)
      continue;
    if (!t->ctx.calls && now - t->born > 3 * (1 + t->tries)) {
      t->tries++;
      t->withOutput = !t->withOutput;
      [self openTap:t];
      continue;
    }
    if (atomic_exchange(&t->ctx.peak, 0) > 0) {
      t->heard = now;
      continue;
    }
    BOOL playing = NO;
    for (NSNumber *p in t.procs)
      if (getU32(p.unsignedIntValue, kAudioProcessPropertyIsRunningOutput))
        playing = YES;
    if (!playing)
      t->heard = now;
    else if (now - t->heard > 12) {
      // L'app joue mais tout est à zéro : on reconstruit, et on prévient une fois
      if (!_warned) {
        _warned = YES;
        [self error:@"Aucun son reçu de cette app"
             detail:@"Si la musique joue, vérifie Réglages Système > Confidentialité et sécurité > "
                    @"Enregistrement de l'écran et de l'audio système."];
      }
      [self openTap:t];
      t->heard = now + 45;
    }
  }
}
- (NSArray *)playingApps {
  NSMutableArray *r = [NSMutableArray array];
  NSMutableSet *seen = [NSMutableSet setWithObject:NSBundle.mainBundle.bundleIdentifier ?: @""];
  for (NSNumber *n in getList(kAudioHardwarePropertyProcessObjectList)) {
    if (!getU32(n.unsignedIntValue, kAudioProcessPropertyIsRunningOutput))
      continue;
    NSString *b = getStr(n.unsignedIntValue, kAudioProcessPropertyBundleID), *name = nil;
    if ([b hasPrefix:@"com.apple.WebKit"]) {
      b = @"com.apple.WebKit";
      name = @"Safari";
    }
    NSRange h = [b rangeOfString:@".helper"];
    if (h.location != NSNotFound)
      b = [b substringToIndex:h.location];
    if (!b.length || [seen containsObject:b])
      continue;
    [seen addObject:b];
    if (!name)
      name = [NSRunningApplication runningApplicationsWithBundleIdentifier:b].firstObject.localizedName;
    if (name)
      [r addObject:@{@"id" : b, @"name" : name}];
  }
  return r;
}

// --- Fichiers
- (void)openFile:(int)d {
  NSOpenPanel *p = [NSOpenPanel openPanel];
  p.allowedContentTypes = @[ UTTypeAudio ];
  p.message = @"Choisis un morceau";
  [p beginSheetModalForWindow:_win
            completionHandler:^(NSModalResponse r) {
              if (r != NSModalResponseOK || !p.URL)
                return;
              NSURL *url = p.URL;
              dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                [self decode:url deck:d];
              });
            }];
}
- (void)decode:(NSURL *)url deck:(int)d {
  ExtAudioFileRef f = NULL;
  int16_t *pcm = NULL;
  int64_t n = 0;
  if (ExtAudioFileOpenURL((__bridge CFURLRef)url, &f) == noErr) {
    AudioStreamBasicDescription c = {0};
    c.mSampleRate = SR;
    c.mFormatID = kAudioFormatLinearPCM;
    c.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    c.mBitsPerChannel = 16;
    c.mChannelsPerFrame = 2;
    c.mFramesPerPacket = 1;
    c.mBytesPerFrame = c.mBytesPerPacket = 4;
    int64_t cap = SR * 60, max = (int64_t)SR * 60 * 60;  // une heure au plus
    if (ExtAudioFileSetProperty(f, kExtAudioFileProperty_ClientDataFormat, sizeof c, &c) == noErr) {
      pcm = malloc(cap * 4);
      while (pcm && n < max) {
        if (n + 65536 > cap) {
          cap *= 2;
          int16_t *q = realloc(pcm, cap * 4);
          if (!q)
            break;
          pcm = q;
        }
        AudioBufferList b;
        b.mNumberBuffers = 1;
        b.mBuffers[0].mNumberChannels = 2;
        b.mBuffers[0].mDataByteSize = 65536 * 4;
        b.mBuffers[0].mData = pcm + n * 2;
        UInt32 got = 65536;
        if (ExtAudioFileRead(f, &got, &b) != noErr || !got)
          break;
        n += got;
      }
    }
    ExtAudioFileDispose(f);
  }
  NSMutableArray *peaks = [NSMutableArray array];
  for (int i = 0; n > 0 && i < 300; i++) {
    int top = 0;
    for (int64_t k = n * i / 300; k < n * (i + 1) / 300; k += 7) {
      int v = abs(pcm[k * 2]);
      if (v > top)
        top = v;
    }
    [peaks addObject:@(top / 32768.0)];
  }
  dispatch_async(dispatch_get_main_queue(), ^{
    if (n < SR / 2) {
      free(pcm);
      [self error:@"Je ne peux pas lire ce fichier"
           detail:@"Les titres Apple Music protégés se jouent depuis l'app Musique, pas en fichier."];
      return;
    }
    if (self->_taps[d]) {
      [self closeTap:self->_taps[d]];
      self->_taps[d] = nil;
    }
    [self setDeck:d mode:D_FILE pcm:pcm frames:n];
    [self send:@"deck"
          with:@{
            @"d" : @(d),
            @"mode" : @"file",
            @"title" : url.URLByDeletingPathExtension.lastPathComponent ?: @"",
            @"dur" : @((double)n / SR),
            @"peaks" : peaks
          }];
  });
}

// --- Synchro automatique
static void syncStep(void *ctx, int i) {
  App *a = (__bridge App *)ctx;
  dispatch_async(dispatch_get_main_queue(), ^{
    [a send:@"step" with:@{@"i" : @(i)}];
  });
}
- (void)sync:(NSArray *)uids {
  [AVCaptureDevice
      requestAccessForMediaType:AVMediaTypeAudio
              completionHandler:^(BOOL ok) {
                dispatch_async(dispatch_get_main_queue(), ^{
                  if (ok)
                    [self runSync:uids];
                  else
                    [self send:@"synced"
                          with:@{
                            @"error" : @"Autorise le micro dans Réglages Système > Confidentialité et "
                                       @"sécurité > Microphone, ou règle les décalages à la main."
                          }];
                });
              }];
}
- (void)runSync:(NSArray *)uids {
  if (_syncing)
    return;
  AudioObjectID mic = kAudioObjectUnknown;
  for (NSNumber *n in getList(kAudioHardwarePropertyDevices))
    if (getU32(n.unsignedIntValue, kAudioDevicePropertyTransportType) == kAudioDeviceTransportTypeBuiltIn &&
        channels(n.unsignedIntValue, kAudioObjectPropertyScopeInput))
      mic = n.unsignedIntValue;
  if (!mic) {
    AudioObjectID def = getU32(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultInputDevice);
    if (def && ![[self kindOf:def] isEqualToString:@"bt"])
      mic = def;
  }
  NSMutableArray<Out *> *list = [NSMutableArray array];
  for (id u in uids)
    if ([u isKindOfClass:NSString.class] && _outs[u].sp && list.count < MAXSP)
      [list addObject:_outs[u]];
  if (!mic || list.count < 2 || list.count != uids.count) {
    [self send:@"synced"
          with:@{
            @"error" : mic ? @"Une enceinte n'est plus active. Réessaie."
                           : @"Je ne trouve pas le micro de l'ordinateur. Règle les décalages à la main."
          }];
    return;
  }
  Mic *m = calloc(1, sizeof *m);
  m->rate = getRate(mic);
  m->cap = (int)(m->rate * 3);
  m->buf = calloc(m->cap, sizeof(float));
  AudioDeviceIOProcID p = NULL;
  OSStatus e = AudioDeviceCreateIOProcID(mic, micProc, m, &p);
  if (e == noErr) {
    e = AudioDeviceStart(mic, p);
    if (e != noErr)
      AudioDeviceDestroyIOProcID(mic, p);
  }
  if (e != noErr) {
    free(m->buf);
    free(m);
    [self
        send:@"synced"
        with:@{@"error" : [NSString stringWithFormat:@"Le micro de l'ordinateur ne démarre pas (code %d).", (int)e]}];
    return;
  }
  _syncing = YES;
  int n = (int)list.count;
  Speaker **sp = calloc(n, sizeof *sp);
  for (int i = 0; i < n; i++)
    sp[i] = list[i].sp;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    double lag[MAXSP] = {0}, lev[MAXSP] = {0};
    int bad = engineSync(self->_eng, sp, n, m, lag, lev, syncStep, (__bridge void *)self);
    AudioDeviceStop(mic, p);
    AudioDeviceDestroyIOProcID(mic, p);
    usleep(100000);
    free(m->buf);
    free(m);
    free(sp);
    NSMutableArray *L = [NSMutableArray array], *V = [NSMutableArray array];
    for (int i = 0; i < n; i++) {
      [L addObject:@(clean(lag[i]))];
      [V addObject:@(fmax(1e-6, clean(lev[i])))];
    }
    dispatch_async(dispatch_get_main_queue(), ^{
      self->_syncing = NO;
      [self send:@"synced" with:@{@"bad" : @(bad), @"lag" : L, @"level" : V}];
      if (self->_pending) {
        self->_pending = NO;
        [self refreshOuts];
        [self send:@"outs" with:@{@"outs" : [self outList]}];
      }
    });
  });
}

// --- Morceau en cours et télécommande (Musique et Spotify)
static NSString *runTool(NSString *path, NSArray<NSString *> *args, NSString **error) {
  NSTask *t = [NSTask new];
  t.executableURL = [NSURL fileURLWithPath:path];
  t.arguments = args;
  NSPipe *o = [NSPipe pipe], *e = [NSPipe pipe];
  t.standardOutput = o;
  t.standardError = error ? (id)e : (id)NSFileHandle.fileHandleWithNullDevice;
  t.standardInput = NSFileHandle.fileHandleWithNullDevice;
  if (![t launchAndReturnError:nil])
    return nil;
  NSData *d = [o.fileHandleForReading readDataToEndOfFile];
  if (error)
    *error = [[NSString alloc] initWithData:[e.fileHandleForReading readDataToEndOfFile]
                                   encoding:NSUTF8StringEncoding];
  [t waitUntilExit];
  NSString *r = [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding];
  return t.terminationStatus == 0 ? [r stringByTrimmingCharactersInSet:NSCharacterSet.newlineCharacterSet]
                                  : nil;
}
static NSString *runScript(NSString *src, BOOL *denied) {
  NSString *err = nil;
  NSString *r = runTool(@"/usr/bin/osascript", @[ @"-e", src ], &err);
  if (denied)
    *denied = err.length && [err rangeOfString:@"-1743"].location != NSNotFound;
  return r;
}
// osascript écrit les images sous la forme «data tdtaFFD8…»
static NSData *hexData(NSString *s) {
  NSRange a = [s rangeOfString:@"data "];
  if (a.location == NSNotFound || s.length < a.location + 20)
    return nil;
  const char *p = [s substringFromIndex:a.location + 9].UTF8String;
  NSMutableData *d = [NSMutableData dataWithCapacity:strlen(p) / 2];
  while (isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1])) {
    char b[3] = {p[0], p[1], 0};
    unsigned char v = (unsigned char)strtoul(b, NULL, 16);
    [d appendBytes:&v length:1];
    p += 2;
  }
  return d;
}
static NSString *dataURL(NSData *d) {
  if (d.length < 100 || d.length > 12000000)
    return nil;
  const unsigned char *b = d.bytes;
  NSString *type = b[0] == 0xFF && b[1] == 0xD8 ? @"jpeg" : b[0] == 0x89 && b[1] == 'P' ? @"png" : nil;
  return type ? [NSString
                    stringWithFormat:@"data:image/%@;base64,%@", type, [d base64EncodedStringWithOptions:0]]
              : nil;
}
// Batterie des enceintes : lue dans les rapports de macOS, toutes les deux minutes
- (void)pollBattery {
  if (!_ready || _batBusy || nowSec() < _batNext)
    return;
  BOOL any = NO;
  for (Out *o in _outs.allValues)
    if ([o.kind isEqualToString:@"bt"])
      any = YES;
  if (!any)
    return;
  _batBusy = YES;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    NSString *bt = runTool(@"/usr/sbin/system_profiler", @[ @"-json", @"SPBluetoothDataType" ], NULL),
             *acc = runTool(@"/usr/bin/pmset", @[ @"-g", @"accps" ], NULL);
    dispatch_async(dispatch_get_main_queue(), ^{
      self->_batBusy = NO;
      self->_batNext = nowSec() + 120;
      [self send:@"bat" with:@{@"bt" : bt ?: @"", @"acc" : acc ?: @""}];
    });
  });
}
- (NSString *)mediaApp {
  NSString *a = _taps[0].app;
  return [a isEqualToString:@"com.apple.Music"] || [a isEqualToString:@"com.spotify.client"] ? a : nil;
}
- (void)pollMedia {
  NSString *app = [self mediaApp];
  if (!_ready || _mediaBusy || nowSec() < _mediaNext)
    return;
  if (!app || ![NSRunningApplication runningApplicationsWithBundleIdentifier:app].count) {
    if (_key) {
      _key = nil;
      [self send:@"track" with:@{}];
    }
    return;
  }
  _mediaBusy = YES;
  _mediaNext = nowSec() + 3;
  BOOL music = [app isEqualToString:@"com.apple.Music"];
  NSString *src = [NSString
      stringWithFormat:@"tell application id \"%@\"\n"
                        "set p to \"0\"\nif player state is playing then set p to \"1\"\n"
                        "set o to 0\ntry\nset o to (player position * 1000) as integer\nend try\n"
                        "try\nset t to current track\n"
                        "return p & linefeed & o & linefeed & ((duration of t) * %@ as integer) & linefeed & "
                        "(name of t) & linefeed & (artist of t) & linefeed & (album of t)\n"
                        "end try\nreturn p & linefeed & o\nend tell",
                       app, music ? @"1000" : @"1"];
  dispatch_async(_mediaQ, ^{
    BOOL no = NO;
    NSString *r = runScript(src, &no);
    dispatch_async(dispatch_get_main_queue(), ^{
      self->_mediaBusy = NO;
      if (![app isEqualToString:[self mediaApp]])
        return;
      if (no) {
        self->_mediaNext = nowSec() + 20;
        self->_key = nil;
        [self send:@"track" with:@{@"app" : app, @"key" : @"", @"denied" : @YES}];
        return;
      }
      if (r)
        [self gotTrack:[r componentsSeparatedByString:@"\n"] app:app];
    });
  });
}
- (void)gotTrack:(NSArray<NSString *> *)f app:(NSString *)app {
  if (f.count < 2)
    return;
  NSString *title = @"", *artist = @"", *album = @"";
  double dur = 0;
  if (f.count >= 6) {
    dur = f[2].doubleValue / 1000;
    title = f[3];
    artist = f[4];
    album = f[5];
  } else if (_note &&
             [app isEqualToString:@"com.apple.Music"]) {  // titre en streaming, absent de la bibliothèque
    NSString * (^s)(NSString *) = ^NSString *(NSString *k) {
      id v = self->_note[k];
      return [v isKindOfClass:NSString.class] ? v : @"";
    };
    title = s(@"Name");
    artist = s(@"Artist");
    album = s(@"Album");
    id t = _note[@"Total Time"];
    if ([t isKindOfClass:NSNumber.class])
      dur = [t doubleValue] / 1000;
  }
  NSString *key = [NSString stringWithFormat:@"%@|%@|%@", title, artist, album];
  [self send:@"track"
        with:@{
          @"app" : app,
          @"key" : key,
          @"title" : title,
          @"artist" : artist,
          @"album" : album,
          @"dur" : @(clean(dur)),
          @"pos" : @(clean(f[1].doubleValue / 1000)),
          @"playing" : [f[0] isEqualToString:@"1"] ? @YES : @NO
        }];
  if ([key isEqualToString:_key])
    return;
  _key = key;
  if (title.length)
    [self findArt:key title:title artist:artist app:app];
}
- (void)findArt:(NSString *)key title:(NSString *)title artist:(NSString *)artist app:(NSString *)app {
  dispatch_async(_mediaQ, ^{
    NSString *url = nil;
    if ([app isEqualToString:@"com.apple.Music"])
      url = dataURL(hexData(
          runScript(
              @"tell application id \"com.apple.Music\" to return raw data of artwork 1 of current track",
              NULL)
              ?: @""));
    dispatch_async(dispatch_get_main_queue(), ^{
      if (![key isEqualToString:self->_key])
        return;
      if (url)
        [self showArt:url key:key];
      else if (self->_net)
        [self searchArt:key title:title artist:artist];
      else
        [self showArt:nil key:key];
    });
  });
}
// Recherche facultative : envoie seulement le titre et l'artiste au catalogue public d'Apple
- (void)searchArt:(NSString *)key title:(NSString *)title artist:(NSString *)artist {
  NSURLComponents *c = [NSURLComponents componentsWithString:@"https://itunes.apple.com/search"];
  c.queryItems = @[
    [NSURLQueryItem queryItemWithName:@"term" value:[NSString stringWithFormat:@"%@ %@", artist, title]],
    [NSURLQueryItem queryItemWithName:@"entity" value:@"song"],
    [NSURLQueryItem queryItemWithName:@"limit" value:@"1"],
    [NSURLQueryItem queryItemWithName:@"country" value:NSLocale.currentLocale.countryCode ?: @"FR"]
  ];
  NSURLSession *s =
      [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration];
  void (^done)(NSString *) = ^(NSString *url) {
    dispatch_async(dispatch_get_main_queue(), ^{
      if ([key isEqualToString:self->_key])
        [self showArt:url key:key];
    });
  };
  [[s dataTaskWithURL:c.URL
      completionHandler:^(NSData *d, NSURLResponse *r, NSError *e) {
        id j = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
        id list = [j isKindOfClass:NSDictionary.class] ? j[@"results"] : nil;
        id one = [list isKindOfClass:NSArray.class] ? [list firstObject] : nil;
        id u = [one isKindOfClass:NSDictionary.class] ? one[@"artworkUrl100"] : nil;
        NSURL *img = [u isKindOfClass:NSString.class]
                         ? [NSURL URLWithString:[u stringByReplacingOccurrencesOfString:@"100x100bb"
                                                                             withString:@"600x600bb"]]
                         : nil;
        if (![img.scheme isEqualToString:@"https"] || ![img.host hasSuffix:@".mzstatic.com"]) {
          done(nil);
          [s finishTasksAndInvalidate];
          return;
        }
        [[s dataTaskWithURL:img
            completionHandler:^(NSData *p, NSURLResponse *r2, NSError *e2) {
              done(p ? dataURL(p) : nil);
            }] resume];
        [s finishTasksAndInvalidate];
      }] resume];
}
- (void)media:(NSString *)what at:(double)t {
  NSString *app = [self mediaApp];
  if (!app)
    return;
  NSString *cmd = [what isEqualToString:@"next"]     ? @"next track"
                  : [what isEqualToString:@"prev"]   ? @"previous track"
                  : [what isEqualToString:@"toggle"] ? @"playpause"
                  : [what isEqualToString:@"seek"]
                      ? [NSString stringWithFormat:@"set player position to %d", (int)t]
                      : nil;
  if (!cmd)
    return;
  dispatch_async(_mediaQ, ^{
    runScript([NSString stringWithFormat:@"tell application id \"%@\" to %@", app, cmd], NULL);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 4), dispatch_get_main_queue(), ^{
      self->_mediaNext = 0;
      [self pollMedia];
    });
  });
}

// --- Commandes venues de la barre de menus, des touches de volume ou du téléphone
- (void)command:(NSString *)what value:(double)v index:(int)i {
  [self send:@"cmd" with:@{@"do" : what, @"v" : @(clean(v)), @"i" : @(i)}];
}
- (void)showArt:(NSString *)url key:(NSString *)key {
  NSRange c = [url ?: @"" rangeOfString:@","];
  NSData *d = url && c.location != NSNotFound
                  ? [[NSData alloc] initWithBase64EncodedString:[url substringFromIndex:c.location + 1]
                                                        options:0]
                  : nil;
  remoteSetArt(_rem, d.bytes, d.length);
  [self send:@"art" with:url ? @{@"key" : key, @"url" : url} : @{@"key" : key}];
}

// --- Icône de la barre de menus
- (void)menuPlay:(id)s {
  [self command:@"toggle" value:0 index:-1];
}
- (void)menuNext:(id)s {
  [self command:@"next" value:0 index:-1];
}
- (void)menuPrev:(id)s {
  [self command:@"prev" value:0 index:-1];
}
- (void)menuVolume:(NSSlider *)s {
  [self command:@"vol" value:lround(s.doubleValue) index:-1];
}
- (void)showWindow:(id)s {
  [_win makeKeyAndOrderFront:nil];
  [NSApp activateIgnoringOtherApps:YES];
}
- (NSMenuItem *)item:(NSString *)title action:(SEL)a key:(NSString *)k in:(NSMenu *)m {
  NSMenuItem *i = [m addItemWithTitle:title action:a keyEquivalent:k];
  if (a)
    i.target = self;
  return i;
}
- (void)buildMenuBar {
  _item = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
  NSImage *img = [NSImage imageWithSystemSymbolName:@"hifispeaker.2.fill" accessibilityDescription:@"Patio"];
  if (img)
    _item.button.image = img;
  else
    _item.button.title = @"♪";
  _item.button.imagePosition = NSImageLeft;
  NSMenu *m = [[NSMenu alloc] initWithTitle:@"Patio"];
  m.autoenablesItems = NO;
  _mTitle = [self item:@"Aucune musique" action:NULL key:@"" in:m];
  _mTitle.enabled = NO;
  _mPlay = [self item:@"Lecture" action:@selector(menuPlay:) key:@"" in:m];
  _mNext = [self item:@"Morceau suivant" action:@selector(menuNext:) key:@"" in:m];
  _mPrev = [self item:@"Morceau précédent" action:@selector(menuPrev:) key:@"" in:m];
  [m addItem:NSMenuItem.separatorItem];
  [self item:@"Volume général" action:NULL key:@"" in:m].enabled = NO;
  NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 230, 30)];
  _mVol = [NSSlider sliderWithValue:70 minValue:0 maxValue:100 target:self action:@selector(menuVolume:)];
  _mVol.frame = NSMakeRect(16, 3, 198, 24);
  _mVol.continuous = YES;
  [box addSubview:_mVol];
  NSMenuItem *vi = [[NSMenuItem alloc] initWithTitle:@"" action:NULL keyEquivalent:@""];
  vi.view = box;
  [m addItem:vi];
  [m addItem:NSMenuItem.separatorItem];
  [self item:@"Afficher la table de mixage" action:@selector(showWindow:) key:@"" in:m];
  NSMenuItem *quit = [m addItemWithTitle:@"Quitter Patio" action:@selector(terminate:) keyEquivalent:@""];
  quit.target = NSApp;
  _item.menu = m;
}
- (void)showState:(NSDictionary *)m {
  NSString * (^s)(NSString *) = ^NSString *(NSString *k) {
    return [m[k] isKindOfClass:NSString.class] ? m[k] : @"";
  };
  BOOL (^b)(NSString *) = ^BOOL(NSString *k) {
    return [m[k] isKindOfClass:NSNumber.class] && [m[k] boolValue];
  };
  NSString *t = s(@"title"), *a = s(@"artist");
  if (t.length > 40)
    t = [[t substringToIndex:39] stringByAppendingString:@"…"];
  _mTitle.title = !t.length ? @"Aucune musique" : a.length ? [NSString stringWithFormat:@"%@ · %@", t, a] : t;
  _mPlay.title = b(@"playing") ? @"Pause" : @"Lecture";
  _mPlay.enabled = _mNext.enabled = _mPrev.enabled = b(@"ctl");
  if ([m[@"master"] isKindOfClass:NSNumber.class])
    _mVol.doubleValue = [m[@"master"] doubleValue];
  _item.button.title = s(@"warn").length ? [@" " stringByAppendingString:s(@"warn")] : @"";
  remoteSetState(_rem, s(@"json").UTF8String);
}

// --- Touches de volume : elles règlent les haut-parleurs de l'ordinateur, et la table suit ce volume
- (void)keysOn:(double)v {
  if (_kDev)
    return;
  AudioObjectID dev = kAudioObjectUnknown;
  for (NSString *uid in _order)
    if ([_outs[uid].kind isEqualToString:@"interne"] && mainVolume(_outs[uid].dev) >= 0) {
      dev = _outs[uid].dev;
      break;
    }
  AudioObjectID def = getU32(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice);
  if (!dev || (def != dev && !setProp(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice,
                                      kAudioObjectPropertyScopeGlobal, sizeof dev, &dev))) {
    [self send:@"keys"
          with:@{
            @"on" : @NO,
            @"why" : @"Je ne peux pas régler les haut-parleurs de l'ordinateur. Utilise le volume de la table."
          }];
    return;
  }
  _kDev = dev;
  _kOldDef = def;
  _kOldVol = mainVolume(dev);
  _kOldMute = isMuted(dev);
  _kMute = NO;
  setMuted(dev, NO);
  [self setKeyVolume:v];
  __weak App *me = self;
  _keyTimer = [NSTimer scheduledTimerWithTimeInterval:.12
                                              repeats:YES
                                                block:^(NSTimer *t) {
                                                  [me watchKeys];
                                                }];
  [self send:@"keys" with:@{@"on" : @YES}];
}
- (void)setKeyVolume:(double)v {
  if (!_kDev || lround(_kVol * 100) == lround(v))
    return;
  Float32 x = (Float32)(v / 100);
  setProp(_kDev, kMainVolume, kAudioObjectPropertyScopeOutput, sizeof x, &x);
  if (v > 0 && isMuted(_kDev))
    setMuted(_kDev, NO);
  _kVol = mainVolume(_kDev);
}
- (void)watchKeys {
  if (!_kDev)
    return;
  AudioObjectID def = getU32(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice);
  if (def != _kDev) {
    // macOS bascule tout seul sur une enceinte qui vient de se connecter : on revient sur le Mac
    if ([[self kindOf:def] isEqualToString:@"bt"] && mainVolume(_kDev) >= 0)
      setProp(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice,
              kAudioObjectPropertyScopeGlobal, sizeof _kDev, &_kDev);
    else {
      [self keysOff:NO];
      [self send:@"keys" with:@{@"on" : @NO}];
    }
    return;
  }
  if (_syncing)
    return;
  float v = mainVolume(_kDev);
  if (v >= 0 && fabsf(v - _kVol) > .004f) {
    _kVol = v;
    [self command:@"vol" value:lround(v * 100) index:-1];
  }
  BOOL mu = isMuted(_kDev);
  if (mu != _kMute) {
    _kMute = mu;
    [self command:@"mute" value:mu ? 1 : 0 index:-1];
  }
}
- (void)keysOff:(BOOL)restoreDefault {
  if (!_kDev)
    return;
  [_keyTimer invalidate];
  _keyTimer = nil;
  Float32 x = _kOldVol;
  setProp(_kDev, kMainVolume, kAudioObjectPropertyScopeOutput, sizeof x, &x);
  setMuted(_kDev, _kOldMute);
  if (restoreDefault && _kOldDef && _kOldDef != _kDev)
    setProp(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice,
            kAudioObjectPropertyScopeGlobal, sizeof _kOldDef, &_kOldDef);
  _kDev = kAudioObjectUnknown;
  _kVol = 0;
}

// --- Télécommande
static void remoteCommand(void *ctx, const char *what, double v, int i) {
  App *a = (__bridge App *)ctx;
  NSString *w = [NSString stringWithUTF8String:what];
  dispatch_async(dispatch_get_main_queue(), ^{
    [a command:w value:v index:i];
  });
}
static NSString *wifiAddress(void) {
  struct ifaddrs *l = NULL;
  NSString *r = nil;
  if (getifaddrs(&l) != 0)
    return nil;
  for (struct ifaddrs *i = l; i && !r; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || strncmp(i->ifa_name, "en", 2) ||
        !(i->ifa_flags & IFF_RUNNING))
      continue;
    uint32_t ip = ntohl(((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr.s_addr);
    if (remoteLocal(ip) && (ip >> 16) != 0xA9FE)
      r = [NSString stringWithFormat:@"%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255];
  }
  freeifaddrs(l);
  return r;
}
static NSString *newCode(void) {
  unsigned char b[16];
  arc4random_buf(b, sizeof b);
  NSMutableString *s = [NSMutableString string];
  for (int i = 0; i < 16; i++)
    [s appendFormat:@"%02x", b[i]];
  return s;
}
static NSString *qrCode(NSString *text) {
  CIFilter *f = [CIFilter filterWithName:@"CIQRCodeGenerator"];
  [f setValue:[text dataUsingEncoding:NSUTF8StringEncoding] forKey:@"inputMessage"];
  [f setValue:@"M" forKey:@"inputCorrectionLevel"];
  if (!f.outputImage)
    return @"";
  NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithCIImage:f.outputImage];
  NSData *d = [r representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
  return d ? [@"data:image/png;base64," stringByAppendingString:[d base64EncodedStringWithOptions:0]] : @"";
}
- (void)remote:(NSString *)what {
  if ([what isEqualToString:@"stop"]) {
    remoteStop(_rem);
    [self send:@"remote" with:@{@"on" : @NO}];
    return;
  }
  NSUserDefaults *u = NSUserDefaults.standardUserDefaults;
  NSString *code = [u stringForKey:kCode];
  if (code.length != 32 || [what isEqualToString:@"new"]) {
    code = newCode();
    [u setObject:code forKey:kCode];
  }
  remoteSetToken(_rem, code.UTF8String);
  NSString *ip = _rem->run ? _remIP : wifiAddress();
  if (!ip || !remoteStart(_rem, ip.UTF8String)) {
    [self send:@"remote"
          with:@{@"on" : @NO, @"why" : @"Connecte l'ordinateur au même Wi-Fi que ton téléphone, puis réessaie."}];
    return;
  }
  _remIP = ip;
  NSString *url = [NSString stringWithFormat:@"http://%@:%d/%@/", ip, _rem->port, code];
  [self send:@"remote" with:@{@"on" : @YES, @"url" : url, @"qr" : qrCode(url)}];
}

// --- Messages de l'interface
- (void)userContentController:(WKUserContentController *)u didReceiveScriptMessage:(WKScriptMessage *)msg {
  NSDictionary *m = msg.body;
  if (![m isKindOfClass:NSDictionary.class] || ![m[@"c"] isKindOfClass:NSString.class])
    return;
  NSString *c = m[@"c"];
  double (^num)(NSString *, double, double) = ^double(NSString *k, double lo, double hi) {
    id v = m[k];
    return [v isKindOfClass:NSNumber.class] ? fmin(hi, fmax(lo, clean([v doubleValue]))) : lo;
  };
  NSString * (^str)(NSString *) = ^NSString *(NSString *k) {
    return [m[k] isKindOfClass:NSString.class] ? m[k] : @"";
  };
  BOOL on = [m[@"on"] isKindOfClass:NSNumber.class] && [m[@"on"] boolValue];
  int d = (int)num(@"d", 0, 1);
  Out *o = _outs[str(@"uid")];
  Deck *k = &_eng->deck[d];
  if ([c isEqualToString:@"ready"]) {
    _ready = YES;
    _apps = [self playingApps];
    [self send:@"init"
          with:@{
            @"state" : [NSUserDefaults.standardUserDefaults stringForKey:kState] ?: @"",
            @"outs" : [self outList],
            @"apps" : _apps
          }];
  } else if ([c isEqualToString:@"on"]) {
    if (o && !_syncing) {
      on ? [self start:o] : [self stop:o];
    }
    [self send:@"outs" with:@{@"outs" : [self outList]}];
  } else if ([c isEqualToString:@"set"]) {
    if (!o.sp || _syncing)
      return;
    o.sp->gain = (float)num(@"gain", 0, 1);
    o.sp->delayMs = (float)num(@"delay", 0, 1000);
    o.sp->eq[0] = (float)num(@"low", -12, 12);
    o.sp->eq[1] = (float)num(@"mid", -12, 12);
    o.sp->eq[2] = (float)num(@"high", -12, 12);
    o.sp->channel = (int)num(@"ch", 0, 3);
  } else if ([c isEqualToString:@"beep"]) {
    if (o.sp)
      o.sp->beep = true;
  } else if ([c isEqualToString:@"sync"]) {
    if ([m[@"uids"] isKindOfClass:NSArray.class])
      [self sync:m[@"uids"]];
  } else if ([c isEqualToString:@"source"]) {
    [self source:d app:str(@"app")];
  } else if ([c isEqualToString:@"open"]) {
    [self openFile:d];
  } else if ([c isEqualToString:@"play"]) {
    pthread_mutex_lock(&_eng->mu);
    k->playing = on && k->mode == D_FILE;
    pthread_mutex_unlock(&_eng->mu);
  } else if ([c isEqualToString:@"seek"]) {
    pthread_mutex_lock(&_eng->mu);
    k->pos = fmin(num(@"t", 0, 1e6) * SR, (double)k->frames);
    k->pg = 0;
    pthread_mutex_unlock(&_eng->mu);
  } else if ([c isEqualToString:@"tempo"]) {
    k->tempo = (float)num(@"v", .5, 2);
  } else if ([c isEqualToString:@"dgain"]) {
    k->gain = (float)num(@"v", 0, 2);
  } else if ([c isEqualToString:@"cross"]) {
    _eng->cross = (float)num(@"v", -1, 1);
  } else if ([c isEqualToString:@"clicks"]) {
    _eng->clicks = on;
  } else if ([c isEqualToString:@"state"]) {
    [self showState:m];
  } else if ([c isEqualToString:@"master"]) {
    [self setKeyVolume:num(@"v", 0, 100)];
  } else if ([c isEqualToString:@"keys"]) {
    if (on)
      [self keysOn:num(@"v", 0, 100)];
    else {
      [self keysOff:YES];
      [self send:@"keys" with:@{@"on" : @NO}];
    }
  } else if ([c isEqualToString:@"remote"]) {
    [self remote:str(@"do")];
  } else if ([c isEqualToString:@"media"]) {
    [self media:str(@"do") at:num(@"t", 0, 86400)];
  } else if ([c isEqualToString:@"net"]) {
    if (on && !_net)
      _key = nil;  // relance la recherche pour le morceau en cours
    _net = on;
  } else if ([c isEqualToString:@"save"]) {
    NSString *j = str(@"json");
    if (j.length && j.length < 200000)
      [NSUserDefaults.standardUserDefaults setObject:j forKey:kState];
  }
}
- (void)tick {
  if (!_ready || !(_win.occlusionState & NSWindowOcclusionStateVisible))
    return;
  NSMutableArray *p = [NSMutableArray array], *pl = [NSMutableArray array], *dk = [NSMutableArray array];
  NSMutableDictionary *sp = [NSMutableDictionary dictionary];
  for (int d = 0; d < 2; d++) {
    pthread_mutex_lock(&_eng->mu);
    double pos = _eng->deck[d].pos / SR;
    BOOL play = _eng->deck[d].playing;
    pthread_mutex_unlock(&_eng->mu);
    [p addObject:@(clean(pos))];
    [pl addObject:play ? @YES : @NO];
    [dk addObject:@(clean(atomic_exchange(&_eng->deck[d].peak, 0)))];
  }
  for (Out *o in _outs.allValues)
    if (o.sp)
      sp[o.uid] = @(clean(atomic_exchange(&o.sp->peak, 0)));
  [self
      send:@"tick"
      with:@{@"p" : p, @"pl" : pl, @"dk" : dk, @"sp" : sp, @"m" : @(clean(atomic_exchange(&_eng->peak, 0)))}];
}
- (void)slow {
  for (Out *o in _outs.allValues)
    if (o.sp) {
      float r = (float)getRate(o.dev);
      if (o.sp->rate != r)
        o.sp->rate = r;
    }
  if (_rem->run && ![wifiAddress() isEqualToString:_remIP]) {
    remoteStop(_rem);
    [self send:@"remote"
          with:@{
            @"on" : @NO,
            @"why" : @"Le Wi-Fi a changé : rouvre la télécommande et scanne le nouveau code."
          }];
  }
  [self watchTaps];
  [self pollMedia];
  [self pollBattery];
  NSArray *a = [self playingApps];
  if (![a isEqualToArray:_apps]) {
    _apps = a;
    [self send:@"apps" with:@{@"apps" : a}];
  }
}

// --- Vie de l'app
- (void)applicationDidFinishLaunching:(NSNotification *)n {
  _outs = [NSMutableDictionary dictionary];
  _order = [NSMutableArray array];
  _eng = engineNew();
  NSString *page = [NSString stringWithContentsOfURL:[NSBundle.mainBundle URLForResource:@"remote"
                                                                           withExtension:@"html"]
                                            encoding:NSUTF8StringEncoding
                                               error:nil];
  _rem = remoteNew(page.length ? page.UTF8String : "", remoteCommand, (__bridge void *)self);
  _icon = [NSData dataWithContentsOfURL:[NSBundle.mainBundle URLForResource:@"phone" withExtension:@"png"]];
  _rem->icon = _icon.bytes;
  _rem->iconLen = _icon.length;
  [self buildMenuBar];
  _mediaQ = dispatch_queue_create("musique", DISPATCH_QUEUE_SERIAL);
  __weak App *moi = self;
  [NSDistributedNotificationCenter.defaultCenter addObserverForName:@"com.apple.Music.playerInfo"
                                                             object:nil
                                                              queue:NSOperationQueue.mainQueue
                                                         usingBlock:^(NSNotification *x) {
                                                           App *s = moi;
                                                           if (!s)
                                                             return;
                                                           s->_note = x.userInfo;
                                                           s->_mediaNext = 0;
                                                           [s pollMedia];
                                                         }];
  [self refreshOuts];
  _activity =
      [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical
                                                   reason:@"Lecture audio"];

  WKWebViewConfiguration *cfg = [WKWebViewConfiguration new];
  cfg.preferences.inactiveSchedulingPolicy =
      WKInactiveSchedulingPolicyNone;  // la table continue de répondre fenêtre fermée
  cfg.websiteDataStore = [WKWebsiteDataStore nonPersistentDataStore];
  [cfg.userContentController addScriptMessageHandler:self name:@"app"];
  NSRect r = NSMakeRect(0, 0, 1240, 860);
  _web = [[WKWebView alloc] initWithFrame:r configuration:cfg];
  _web.navigationDelegate = self;
  _win = [[NSWindow alloc] initWithContentRect:r
                                     styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                               NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                       backing:NSBackingStoreBuffered
                                         defer:NO];
  _win.releasedWhenClosed = NO;
  _win.title = @"Patio";
  _win.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
  _win.backgroundColor = [NSColor colorWithSRGBRed:.055 green:.059 blue:.071 alpha:1];
  _win.contentMinSize = NSMakeSize(1000, 600);
  _win.contentView = _web;
  [_win center];
  [_win setFrameAutosaveName:@"table"];
  [_win makeKeyAndOrderFront:nil];
  NSString *html = [NSString stringWithContentsOfURL:[NSBundle.mainBundle URLForResource:@"mixer"
                                                                           withExtension:@"html"]
                                            encoding:NSUTF8StringEncoding
                                               error:nil];
  [_web loadHTMLString:html ?: @"Fichier mixer.html manquant." baseURL:nil];
  [NSApp activateIgnoringOtherApps:YES];

  __weak App *me = self;
  _listener = ^(UInt32 k, const AudioObjectPropertyAddress *a) {
    App *s = me;
    if (!s)
      return;
    [s refreshOuts];
    s->_batNext = nowSec() + 4;  // une enceinte vient d'arriver ou de partir
    [s send:@"outs" with:@{@"outs" : [s outList]}];
  };
  AudioObjectPropertyAddress a = addr(kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal);
  AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &a, dispatch_get_main_queue(), _listener);
  _fast = [NSTimer scheduledTimerWithTimeInterval:.05
                                          repeats:YES
                                            block:^(NSTimer *t) {
                                              [me tick];
                                            }];
  _slow = [NSTimer scheduledTimerWithTimeInterval:1
                                          repeats:YES
                                            block:^(NSTimer *t) {
                                              [me slow];
                                            }];
}
- (void)webView:(WKWebView *)w
    decidePolicyForNavigationAction:(WKNavigationAction *)a
                    decisionHandler:(void (^)(WKNavigationActionPolicy))h {
  h([a.request.URL.absoluteString isEqualToString:@"about:blank"] ? WKNavigationActionPolicyAllow
                                                                  : WKNavigationActionPolicyCancel);
}
// Fermer la fenêtre laisse la musique jouer : l'icône de la barre de menus reste disponible
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a {
  return NO;
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)a hasVisibleWindows:(BOOL)v {
  [self showWindow:nil];
  return NO;
}
- (void)applicationWillTerminate:(NSNotification *)n {
  [self keysOff:YES];
  remoteStop(_rem);
  for (int d = 0; d < 2; d++)
    if (_taps[d])
      [self closeTap:_taps[d]];
  for (Out *o in _outs.allValues)
    if (o.sp) {
      AudioDeviceStop(o.dev, o.proc);
      AudioDeviceDestroyIOProcID(o.dev, o.proc);
    }
}
@end

static NSMenuItem *submenu(NSMenu *bar, NSString *title) {
  NSMenuItem *i = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
  i.submenu = [[NSMenu alloc] initWithTitle:title];
  [bar addItem:i];
  return i;
}
int main(int argc, const char *argv[]) {
  @autoreleasepool {
    NSApplication *app = NSApplication.sharedApplication;
    static App *delegate;
    delegate = [App new];
    app.delegate = delegate;
    // Une mise à jour arrête l'app avec SIGTERM : on quitte proprement pour rétablir le volume du Mac
    signal(SIGTERM, SIG_IGN);
    static dispatch_source_t term;
    term = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(term, ^{
      [NSApp terminate:nil];
    });
    dispatch_resume(term);
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    NSMenu *bar = [NSMenu new];
    [submenu(bar, @"Patio").submenu addItemWithTitle:@"Quitter Patio"
                                              action:@selector(terminate:)
                                       keyEquivalent:@"q"];
    [submenu(bar, @"Fenêtre").submenu addItemWithTitle:@"Fermer la fenêtre"
                                                action:@selector(performClose:)
                                         keyEquivalent:@"w"];
    NSMenu *ed = submenu(bar, @"Édition").submenu;
    [ed addItemWithTitle:@"Couper" action:@selector(cut:) keyEquivalent:@"x"];
    [ed addItemWithTitle:@"Copier" action:@selector(copy:) keyEquivalent:@"c"];
    [ed addItemWithTitle:@"Coller" action:@selector(paste:) keyEquivalent:@"v"];
    [ed addItemWithTitle:@"Tout sélectionner" action:@selector(selectAll:) keyEquivalent:@"a"];
    app.mainMenu = bar;
    [app run];
  }
  return 0;
}
