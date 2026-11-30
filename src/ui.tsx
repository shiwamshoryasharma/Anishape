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

export const Section = ({title, children, right}: {title: string; children: React.ReactNode; right?: React.ReactNode}) => (
  <View style={{marginBottom: 14}}>
    <View style={{flexDirection: 'row', alignItems: 'center', marginBottom: 8}}>
      <View style={{width: 3, height: 12, borderRadius: 2, backgroundColor: C.accent, marginRight: 8}} />
      <Text style={{color: C.dim, fontSize: 11, fontWeight: '700', letterSpacing: 1.4, flex: 1}}>{title.toUpperCase()}</Text>
      {right}
    </View>
    <View style={{gap: 8}}>{children}</View>
  </View>
);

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
