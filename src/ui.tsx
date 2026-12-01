import React, {useEffect, useRef, useState} from 'react';
import {Animated, Easing, PanResponder, Pressable, Text, TextInput, View, ViewStyle} from 'react-native';
import {C, ICON} from './theme';

export const Icon = ({g, size = 16, color = C.text}: {g: string; size?: number; color?: string}) => (
  <Text style={{fontFamily: ICON, fontSize: size, color}}>{g}</Text>
);

/** Button with hover glow and press spring. */
export function Btn({label, icon, onPress, active, disabled, tone, style, compact}: {
  label?: string; icon?: string; onPress?: () => void; active?: boolean; disabled?: boolean;
  tone?: string; style?: ViewStyle; compact?: boolean;
}) {
  const s = useRef(new Animated.Value(1)).current;
  const [hover, setHover] = useState(false);
  const col = tone ?? C.accent;
  const spring = (v: number) => Animated.spring(s, {toValue: v, useNativeDriver: true, speed: 40, bounciness: 6}).start();
  return (
    <Pressable
      accessibilityRole="button"
      accessibilityLabel={label}
      disabled={disabled}
      onPress={onPress}
      onPressIn={() => spring(0.94)}
      onPressOut={() => spring(1)}
      onHoverIn={() => setHover(true)}
      onHoverOut={() => setHover(false)}>
      <Animated.View
        style={[{
          transform: [{scale: s}], flexDirection: 'row', alignItems: 'center', justifyContent: 'center', gap: 7,
          paddingHorizontal: compact ? 9 : 12, height: compact ? 28 : 34, borderRadius: 9,
          backgroundColor: active ? col + '26' : hover ? '#ffffff12' : '#ffffff08',
          borderWidth: 1, borderColor: active ? col : hover ? C.line2 : C.line, opacity: disabled ? 0.4 : 1,
          boxShadow: active ? `0 0 14px ${col}55` : undefined,
        } as any, style]}>
        {icon ? <Icon g={icon} color={active ? col : C.text} /> : null}
        {label ? <Text style={{color: active ? col : C.text, fontSize: 12.5, fontWeight: '600'}}>{label}</Text> : null}
      </Animated.View>
    </Pressable>
  );
}

/** Panel section; with `collapsible` the header toggles the body. */
export function Section({title, children, right, collapsible, defaultOpen = true}: {title: string; children: React.ReactNode; right?: React.ReactNode; collapsible?: boolean; defaultOpen?: boolean}) {
  const [open, setOpen] = useState(defaultOpen);
  const shown = !collapsible || open;
  return (
    <View style={{marginBottom: 12}}>
      <Pressable accessibilityRole={collapsible ? 'button' : undefined} accessibilityLabel={collapsible ? `${title} section` : undefined} disabled={!collapsible} onPress={() => setOpen(!open)}
        style={{flexDirection: 'row', alignItems: 'center', marginBottom: shown ? 8 : 0, height: 20}}>
        {collapsible ? <Text style={{color: C.faint, fontSize: 9, width: 12}}>{open ? '▼' : '▶'}</Text> : <View style={{width: 3, height: 12, borderRadius: 2, backgroundColor: C.accent, marginRight: 8}} />}
        <Text style={{color: C.dim, fontSize: 11, fontWeight: '700', letterSpacing: 1.3, flex: 1}}>{title.toUpperCase()}</Text>
        {right}
      </Pressable>
      {shown ? <View style={{gap: 8}}>{children}</View> : null}
    </View>
  );
}

/** Left-rail tool: glyph over a short label, tooltip with the long name and shortcut on hover. */
export function ToolButton({glyph, label, tip, active, disabled, onPress, tone = C.accent, a11y}: {
  glyph: string; label: string; tip?: string; active?: boolean; disabled?: boolean; onPress?: () => void; tone?: string; a11y?: string;
}) {
  const [hover, setHover] = useState(false);
  return (
    <View style={{zIndex: hover ? 60 : 1}}>
      <Pressable accessibilityRole="button" accessibilityLabel={a11y ?? label} disabled={disabled} onPress={onPress} onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)}
        style={{width: 46, height: 46, borderRadius: 10, alignItems: 'center', justifyContent: 'center', opacity: disabled ? 0.35 : 1, borderWidth: 1,
          backgroundColor: active ? tone + '24' : hover ? '#ffffff12' : 'transparent', borderColor: active ? tone + '99' : 'transparent'}}>
        <Text style={{fontSize: 18, lineHeight: 22, color: active ? tone : C.text}}>{glyph}</Text>
        <Text style={{fontSize: 9.5, color: active ? tone : C.dim, marginTop: 1}}>{label}</Text>
      </Pressable>
      {hover && tip ? (
        <View pointerEvents="none" style={{position: 'absolute', left: 54, top: 10, height: 26, width: tip.length * 6.4 + 22, borderRadius: 7, backgroundColor: '#1b2338', borderWidth: 1, borderColor: C.line2, justifyContent: 'center', paddingHorizontal: 10}}>
          <Text numberOfLines={1} style={{color: C.text, fontSize: 11.5}}>{tip}</Text>
        </View>
      ) : null}
    </View>
  );
}

/** Small pill used in the viewport overlays and the status bar. */
export function Pill({label, active, onPress, a11y, tone = C.accent, disabled}: {label: string; active?: boolean; onPress?: () => void; a11y?: string; tone?: string; disabled?: boolean}) {
  const [hover, setHover] = useState(false);
  return (
    <Pressable accessibilityRole="button" accessibilityLabel={a11y ?? label} disabled={disabled} onPress={onPress} onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)}
      style={{height: 24, paddingHorizontal: 9, borderRadius: 7, justifyContent: 'center', opacity: disabled ? 0.4 : 1, borderWidth: 1,
        backgroundColor: active ? tone + '26' : hover ? '#ffffff14' : 'transparent', borderColor: active ? tone + '88' : 'transparent'}}>
      <Text style={{color: active ? tone : C.text, fontSize: 11.5, fontWeight: '600'}}>{label}</Text>
    </Pressable>
  );
}

/** Floating translucent group that sits on top of the viewport. */
export const Floating = ({children, style}: {children: React.ReactNode; style: ViewStyle}) => (
  <View style={[{position: 'absolute', flexDirection: 'row', alignItems: 'center', gap: 2, padding: 3, borderRadius: 10, backgroundColor: '#0d111bdd', borderWidth: 1, borderColor: C.line2}, style]}>{children}</View>
);

export type MenuItem = {label: string; hint?: string; onPress?: () => void; disabled?: boolean; divider?: boolean; check?: boolean};

/** Menu-bar header (File / Edit / ...). The popover itself is drawn by MenuPopover at the root so it can sit above everything. */
export function MenuHeader({label, open, onPress, onX}: {label: string; open: boolean; onPress: () => void; onX: (x: number) => void}) {
  const [hover, setHover] = useState(false);
  return (
    <Pressable accessibilityRole="button" accessibilityLabel={label} onPress={onPress} onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)} onLayout={e => onX(e.nativeEvent.layout.x)}
      style={{height: 28, paddingHorizontal: 10, borderRadius: 7, justifyContent: 'center', backgroundColor: open ? '#ffffff1c' : hover ? '#ffffff10' : 'transparent'}}>
      <Text style={{color: C.text, fontSize: 12.5, fontWeight: '600'}}>{label}</Text>
    </Pressable>
  );
}

export function MenuPopover({x, items, onClose}: {x: number; items: MenuItem[]; onClose: () => void}) {
  const [hot, setHot] = useState(-1);
  return (
    <View style={{position: 'absolute', top: 38, left: x, width: 250, padding: 4, borderRadius: 11, backgroundColor: C.panel2, borderWidth: 1, borderColor: C.line2, zIndex: 80, boxShadow: '0 12px 32px #000000aa'} as any}>
      {items.map((it, i) => it.divider ? <View key={i} style={{height: 1, backgroundColor: C.line2, marginVertical: 4}} /> : (
        <Pressable key={i} accessibilityRole="menuitem" accessibilityLabel={it.label} disabled={it.disabled} onHoverIn={() => setHot(i)} onHoverOut={() => setHot(-1)}
          onPress={() => { onClose(); it.onPress?.(); }}
          style={{height: 30, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 10, borderRadius: 7, opacity: it.disabled ? 0.38 : 1, backgroundColor: hot === i && !it.disabled ? C.accent + '22' : 'transparent'}}>
          <Text style={{width: 16, color: C.accent, fontSize: 12}}>{it.check ? '✓' : ''}</Text>
          <Text style={{flex: 1, color: C.text, fontSize: 12.5}}>{it.label}</Text>
          {it.hint ? <Text style={{color: C.faint, fontSize: 11}}>{it.hint}</Text> : null}
        </Pressable>
      ))}
    </View>
  );
}

export function Chip({text, color = C.dim}: {text: string; color?: string}) {
  return (
    <View style={{paddingHorizontal: 8, height: 20, borderRadius: 10, backgroundColor: color + '1f', borderWidth: 1, borderColor: color + '55', justifyContent: 'center'}}>
      <Text style={{color, fontSize: 10.5, fontWeight: '700'}}>{text}</Text>
    </View>
  );
}

/** Pulsing status dot (cheap native-driver VFX). */
export function Pulse({color}: {color: string}) {
  const v = useRef(new Animated.Value(0)).current;
  useEffect(() => {
    const a = Animated.loop(Animated.timing(v, {toValue: 1, duration: 1800, easing: Easing.out(Easing.quad), useNativeDriver: true}));
    a.start();
    return () => a.stop();
  }, [v]);
  return (
    <View style={{width: 12, height: 12, alignItems: 'center', justifyContent: 'center'}}>
      <Animated.View style={{position: 'absolute', width: 12, height: 12, borderRadius: 6, backgroundColor: color,
        opacity: v.interpolate({inputRange: [0, 1], outputRange: [0.5, 0]}), transform: [{scale: v.interpolate({inputRange: [0, 1], outputRange: [0.6, 2]})}]}} />
      <View style={{width: 6, height: 6, borderRadius: 3, backgroundColor: color}} />
    </View>
  );
}

export function Slider({value, min, max, onChange, color = C.accent}: {value: number; min: number; max: number; onChange: (v: number) => void; color?: string}) {
  const w = useRef(1);
  const cb = useRef(onChange);
  cb.current = onChange;
  const lim = useRef({min, max});
  lim.current = {min, max};
  const apply = (x: number) => {
    const t = Math.min(1, Math.max(0, x / w.current));
    cb.current(lim.current.min + t * (lim.current.max - lim.current.min));
  };
  const pr = useRef(PanResponder.create({
    onStartShouldSetPanResponder: () => true,
    onMoveShouldSetPanResponder: () => true,
    onPanResponderGrant: e => apply(e.nativeEvent.locationX),
    onPanResponderMove: e => apply(e.nativeEvent.locationX),
  })).current;
  const t = Math.min(1, Math.max(0, (value - min) / (max - min || 1)));
  return (
    <View style={{height: 22, justifyContent: 'center'}} onLayout={e => { w.current = e.nativeEvent.layout.width; }}>
      <View pointerEvents="none" style={{height: 4, borderRadius: 2, backgroundColor: C.line2}}>
        <View style={{width: `${t * 100}%`, height: 4, borderRadius: 2, backgroundColor: color}} />
      </View>
      <View pointerEvents="none" style={{position: 'absolute', left: `${t * 100}%`, marginLeft: -7, width: 14, height: 14, borderRadius: 7, backgroundColor: '#fff', borderWidth: 3, borderColor: color, boxShadow: `0 0 10px ${color}88`} as any} />
      <View style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0}} {...pr.panHandlers} />
    </View>
  );
}

export function NumField({label, value, onCommit, color = C.dim, group}: {label: string; value: number; onCommit: (v: number) => void; color?: string; group?: string}) {
  const a11y = group ? `${group} ${label}` : label;
  const fmt = (v: number) => String(Math.round(v * 1000) / 1000);
  const [txt, setTxt] = useState(fmt(value));
  const [focus, setFocus] = useState(false);
  useEffect(() => { if (!focus) { setTxt(fmt(value)); } }, [value, focus]);
  const commit = () => {
    const n = parseFloat(txt.replace(',', '.'));
    if (Number.isFinite(n)) { onCommit(n); } else { setTxt(fmt(value)); }
  };
  return (
    <View style={{flex: 1, flexDirection: 'row', alignItems: 'center', height: 30, borderRadius: 8, backgroundColor: '#ffffff08', borderWidth: 1, borderColor: focus ? C.accent : C.line}}>
      <Text style={{width: 20, textAlign: 'center', color, fontSize: 11, fontWeight: '800'}}>{label}</Text>
      <TextInput
        accessibilityLabel={a11y}
        value={txt} onChangeText={setTxt} onFocus={() => setFocus(true)}
        onBlur={() => { setFocus(false); commit(); }} onSubmitEditing={commit}
        selectTextOnFocus
        style={{flex: 1, color: C.text, fontSize: 12.5, paddingVertical: 0, paddingHorizontal: 2, height: 28}} />
      <Pressable accessibilityRole="button" accessibilityLabel={`${a11y} decrease`} onPress={() => onCommit(value - 0.1)} style={{paddingHorizontal: 4}}><Text style={{color: C.faint}}>−</Text></Pressable>
      <Pressable accessibilityRole="button" accessibilityLabel={`${a11y} increase`} onPress={() => onCommit(value + 0.1)} style={{paddingHorizontal: 4}}><Text style={{color: C.faint}}>+</Text></Pressable>
    </View>
  );
}

export const Row = ({children, gap = 6}: {children: React.ReactNode; gap?: number}) => (
  <View style={{flexDirection: 'row', gap, alignItems: 'center'}}>{children}</View>
);

export function Segmented({options, value, onChange}: {options: string[]; value: string; onChange: (v: string) => void}) {
  return (
    <View style={{flexDirection: 'row', backgroundColor: '#ffffff08', borderRadius: 9, borderWidth: 1, borderColor: C.line, padding: 2}}>
      {options.map(o => (
        <Pressable key={o} onPress={() => onChange(o)} style={{flex: 1, height: 26, borderRadius: 7, alignItems: 'center', justifyContent: 'center', backgroundColor: o === value ? C.accent + '28' : 'transparent'}}>
          <Text style={{color: o === value ? C.accent : C.dim, fontSize: 11.5, fontWeight: '700'}}>{o}</Text>
        </Pressable>
      ))}
    </View>
  );
}
