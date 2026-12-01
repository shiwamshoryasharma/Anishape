// Reusable controls for the workbench: icon, buttons with tooltips and disabled reasons, fields, sections, splitter, menu, pills.
import React, {useEffect, useRef, useState} from 'react';
import {PanResponder, Pressable, Text, TextInput, View, ViewStyle} from 'react-native';
import {G, T} from './tokens';

/** Set by the document layer: gives keyboard focus back to the native viewport after a button/menu action so shortcuts keep working. */
export const focusViewport = {fn: () => {}};
const press = (f?: (e: any) => void) => (e: any) => { f?.(e); focusViewport.fn(); };

export const Ico = ({g, size = 16, color = T.text}: {g: string; size?: number; color?: string}) => (
  <Text style={{fontFamily: T.icon, fontSize: size, color, width: size + 2, textAlign: 'center', lineHeight: size + 4}}>{g}</Text>
);

/** Primitive silhouettes drawn with views (the icon font has no cylinder/sphere); same 1.5 dip stroke as the font icons. */
export function ShapeIcon({kind, size = 16, color = T.text}: {kind: string; size?: number; color?: string}) {
  const s = size - 3, bw = 1.5;
  const base = {borderWidth: bw, borderColor: color} as ViewStyle;
  let inner: React.ReactNode;
  if (kind === 'sphere') { inner = <View style={[base, {width: s, height: s, borderRadius: s / 2}]} />; }
  else if (kind === 'cylinder') { inner = <View style={[base, {width: s * 0.72, height: s, borderRadius: s * 0.3}]} />; }
  else if (kind === 'frame') { inner = <View style={{width: s, height: s}}><View style={{position: 'absolute', left: 1, top: 0, width: bw, height: s - 1, backgroundColor: T.z}} /><View style={{position: 'absolute', left: 1, bottom: 1, width: s - 1, height: bw, backgroundColor: T.x}} /><View style={{position: 'absolute', left: 1, bottom: 1, width: s * 0.6, height: bw, backgroundColor: T.y, transform: [{rotate: '-35deg'}]}} /></View>; }
  else if (kind === 'part') { return <Ico g={G.repair} size={size} color={color} />; }
  else if (kind === 'mesh') { return <Ico g={G.cube} size={size} color={color} />; }
  else { inner = <View style={[base, {width: s, height: s, borderRadius: 2}]} />; }
  return <View style={{width: size + 2, height: size + 2, alignItems: 'center', justifyContent: 'center'}}>{inner}</View>;
}

/** Hover tooltip; `reason` (why a control is disabled) is shown in the warning colour. */
export function Tip({text, reason, below = true, w}: {text: string; reason?: string; below?: boolean; w?: number}) {
  const width = w ?? Math.min(300, Math.max(text.length, (reason ?? '').length * 0.9) * 6.4 + 22);
  return (
    <View pointerEvents="none" style={{position: 'absolute', zIndex: 90, ...(below ? {top: '100%', marginTop: 6, left: 0} : {left: '100%', marginLeft: 6, top: 0}), width, padding: 7, borderRadius: 7, backgroundColor: '#0b1020', borderWidth: 1, borderColor: T.border}}>
      <Text style={{color: T.text, fontSize: 11.5}}>{text}</Text>
      {reason ? <Text style={{color: T.orange, fontSize: 11, marginTop: 2}}>{reason}</Text> : null}
    </View>
  );
}

type BtnProps = {icon?: string; shape?: string; text?: string; label: string; tip?: string; onPress?: (e: any) => void; active?: boolean; disabled?: boolean; reason?: string;
  tone?: string; compact?: boolean; below?: boolean; style?: ViewStyle; a11y?: string};

/** Toolbar button: icon (+ optional text). Disabled buttons stay visible and say why in their tooltip. */
export function TBtn({icon, shape, text, label, tip, onPress, active, disabled, reason, tone = T.cyan, below = true, style, a11y}: BtnProps) {
  const [hover, setHover] = useState(false);
  const fg = disabled ? T.muted : active ? tone : T.text;
  return (
    <View style={{zIndex: hover ? 70 : 1}}>
      <Pressable accessibilityRole="button" accessibilityLabel={a11y ?? label} accessibilityState={{disabled: !!disabled, selected: !!active}} onPress={disabled ? undefined : press(onPress)}
        onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)}
        style={[{height: 28, minWidth: 28, paddingHorizontal: text ? 8 : 5, borderRadius: 4, flexDirection: 'row', alignItems: 'center', justifyContent: 'center', gap: 6, borderWidth: 1, opacity: disabled ? 0.5 : 1,
          backgroundColor: active ? tone + '22' : hover && !disabled ? T.hover : 'transparent', borderColor: active ? tone + '88' : 'transparent'}, style]}>
        {icon ? <Ico g={icon} size={15} color={fg} /> : null}
        {shape ? <ShapeIcon kind={shape} size={15} color={fg} /> : null}
        {text ? <Text style={{color: fg, fontSize: 12, fontWeight: '600'}}>{text}</Text> : null}
      </Pressable>
      {hover ? <Tip text={tip ?? label} reason={disabled ? reason : undefined} below={below} /> : null}
    </View>
  );
}

export const VSep = () => <View style={{width: 1, height: 20, backgroundColor: T.border, marginHorizontal: 6}} />;

export function Pill({label, active, onPress, a11y, tone = T.cyan, disabled, reason}: {label: string; active?: boolean; onPress?: () => void; a11y?: string; tone?: string; disabled?: boolean; reason?: string}) {
  const [hover, setHover] = useState(false);
  return (
    <View style={{zIndex: hover ? 70 : 1}}>
      <Pressable accessibilityRole="button" accessibilityLabel={a11y ?? label} accessibilityState={{disabled: !!disabled, selected: !!active}} onPress={disabled ? undefined : press(onPress)} onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)}
        style={{height: 22, paddingHorizontal: 8, borderRadius: 4, justifyContent: 'center', opacity: disabled ? 0.5 : 1, borderWidth: 1, backgroundColor: active ? tone + '24' : hover && !disabled ? T.hover : 'transparent', borderColor: active ? tone + '88' : 'transparent'}}>
        <Text style={{color: disabled ? T.muted : active ? tone : T.text, fontSize: 11.5, fontWeight: '600'}}>{label}</Text>
      </Pressable>
      {hover && disabled && reason ? <Tip text={label} reason={reason} /> : null}
    </View>
  );
}

export const Floating = ({children, style}: {children: React.ReactNode; style: ViewStyle}) => (
  <View style={[{position: 'absolute', flexDirection: 'row', alignItems: 'center', gap: 2, padding: 3, borderRadius: 9, backgroundColor: '#101521e6', borderWidth: 1, borderColor: T.border}, style]}>{children}</View>
);

export function Section({title, children, right, collapsible, defaultOpen = true}: {title: string; children: React.ReactNode; right?: React.ReactNode; collapsible?: boolean; defaultOpen?: boolean}) {
  const [open, setOpen] = useState(defaultOpen);
  const shown = !collapsible || open;
  return (
    <View style={{marginBottom: 10}}>
      <Pressable accessibilityRole={collapsible ? 'button' : undefined} accessibilityLabel={collapsible ? `${title} section` : undefined} disabled={!collapsible} onPress={() => setOpen(!open)}
        style={{flexDirection: 'row', alignItems: 'center', height: 24, marginBottom: shown ? 6 : 0}}>
        {collapsible ? <Ico g={open ? G.down : G.right} size={10} color={T.muted} /> : null}
        <Text style={{color: T.text2, fontSize: 11.5, fontWeight: '700', letterSpacing: 0.8, flex: 1, marginLeft: collapsible ? 4 : 0}}>{title.toUpperCase()}</Text>
        {right}
      </Pressable>
      {shown ? <View style={{gap: 8}}>{children}</View> : null}
    </View>
  );
}

/** Numeric field: commits on Enter/blur, reverts on garbage, +/- steppers. Accessible name = "<group> <label>". */
export function Num({label, value, onCommit, color = T.muted, group, step = 0.1, unit}: {label: string; value: number; onCommit: (v: number) => void; color?: string; group?: string; step?: number; unit?: string}) {
  const a11y = group ? `${group} ${label}` : label;
  const fmt = (v: number) => String(Math.round(v * 1000) / 1000);
  const [txt, setTxt] = useState(fmt(value));
  const [focus, setFocus] = useState(false);
  useEffect(() => { if (!focus) { setTxt(fmt(value)); } }, [value, focus]);
  const commit = () => { const n = parseFloat(txt.replace(',', '.')); if (Number.isFinite(n)) { if (n !== value) { onCommit(n); } } else { setTxt(fmt(value)); } };
  return (
    <View style={{flex: 1, flexDirection: 'row', alignItems: 'center', height: 30, borderRadius: 7, backgroundColor: T.raised, borderWidth: 1, borderColor: focus ? T.borderActive : T.border}}>
      <Text style={{width: 22, textAlign: 'center', color, fontSize: 11, fontWeight: '800'}}>{label}</Text>
      <TextInput accessibilityLabel={a11y} value={txt} onChangeText={setTxt} onFocus={() => setFocus(true)} onBlur={() => { setFocus(false); commit(); }} onSubmitEditing={commit} selectTextOnFocus
        style={{flex: 1, color: T.text, fontSize: 12.5, paddingVertical: 0, paddingHorizontal: 2, height: 28}} />
      {unit ? <Text style={{color: T.muted, fontSize: 10.5, marginRight: 3}}>{unit}</Text> : null}
      <Pressable accessibilityRole="button" accessibilityLabel={`${a11y} decrease`} onPress={() => onCommit(value - step)} style={{paddingHorizontal: 4}}><Text style={{color: T.muted}}>−</Text></Pressable>
      <Pressable accessibilityRole="button" accessibilityLabel={`${a11y} increase`} onPress={() => onCommit(value + step)} style={{paddingHorizontal: 4}}><Text style={{color: T.muted}}>+</Text></Pressable>
    </View>
  );
}

/** Horizontal slider that reports the start and end of a drag, so a whole drag can be ONE undo step. */
export function RangeSlider({value, min, max, onStart, onChange, onEnd, label}: {value: number; min: number; max: number; onStart: () => void; onChange: (v: number) => void; onEnd: () => void; label: string}) {
  const w = useRef(1);
  const cb = useRef({onStart, onChange, onEnd, min, max});
  cb.current = {onStart, onChange, onEnd, min, max};
  const apply = (x: number) => { const t = Math.min(1, Math.max(0, x / w.current)); cb.current.onChange(cb.current.min + t * (cb.current.max - cb.current.min)); };
  const pr = useRef(PanResponder.create({
    onStartShouldSetPanResponder: () => true, onMoveShouldSetPanResponder: () => true, onPanResponderTerminationRequest: () => false,
    onPanResponderGrant: e => { cb.current.onStart(); apply(e.nativeEvent.locationX); },
    onPanResponderMove: e => apply(e.nativeEvent.locationX),
    onPanResponderRelease: () => cb.current.onEnd(), onPanResponderTerminate: () => cb.current.onEnd(),
  })).current;
  const t = Math.min(1, Math.max(0, (value - min) / (max - min || 1)));
  return (
    <View accessible accessibilityRole="adjustable" accessibilityLabel={label} accessibilityValue={{text: value.toFixed(3)}} style={{height: 24, justifyContent: 'center'}} onLayout={e => { w.current = e.nativeEvent.layout.width; }}>
      <View pointerEvents="none" style={{height: 4, borderRadius: 2, backgroundColor: T.border}}><View style={{width: `${t * 100}%`, height: 4, borderRadius: 2, backgroundColor: T.cyan}} /></View>
      <View pointerEvents="none" style={{position: 'absolute', left: `${t * 100}%`, marginLeft: -7, width: 14, height: 14, borderRadius: 7, backgroundColor: T.text, borderWidth: 3, borderColor: T.cyan}} />
      <View style={{position: 'absolute', left: 0, right: 0, top: 0, bottom: 0}} {...pr.panHandlers} />
    </View>
  );
}

/** A panel that throws while rendering shows its error here instead of blanking the whole window; it recovers when `resetKey` changes. */
export class PanelBoundary extends React.Component<{children: React.ReactNode; resetKey?: string; name: string}, {error: string | null; key?: string}> {
  state: {error: string | null; key?: string} = {error: null};
  static getDerivedStateFromError(e: any) { return {error: String(e?.message ?? e)}; }
  static getDerivedStateFromProps(p: {resetKey?: string}, s: {error: string | null; key?: string}) { return p.resetKey !== s.key ? {error: null, key: p.resetKey} : null; }
  render() {
    if (this.state.error) {
      return <View accessibilityLabel={`${this.props.name} error`} style={{padding: 12, gap: 4}}><Text style={{color: T.danger, fontSize: 12, fontWeight: '700'}}>The {this.props.name} panel failed to draw</Text><Text style={{color: T.text2, fontSize: 11.5}}>{this.state.error}</Text></View>;
    }
    return this.props.children;
  }
}

export const Row = ({children, gap = 6}: {children: React.ReactNode; gap?: number}) => <View style={{flexDirection: 'row', gap, alignItems: 'center'}}>{children}</View>;

export function SearchField({value, onChange, placeholder, a11y, onSubmit, width}: {value: string; onChange: (v: string) => void; placeholder: string; a11y: string; onSubmit?: () => void; width?: number}) {
  return (
    <View style={{height: 30, width, flexDirection: 'row', alignItems: 'center', borderRadius: 7, backgroundColor: T.raised, borderWidth: 1, borderColor: T.border, paddingHorizontal: 8, gap: 6}}>
      <Ico g={G.search} size={12} color={T.muted} />
      <TextInput accessibilityLabel={a11y} placeholder={placeholder} placeholderTextColor={T.muted} value={value} onChangeText={onChange} onSubmitEditing={onSubmit} style={{flex: 1, color: T.text, fontSize: 12, paddingVertical: 0, height: 28}} />
    </View>
  );
}

export function StatusPill({text, tone = T.text2, dot}: {text: string; tone?: string; dot?: string}) {
  return (
    <View style={{height: 22, paddingHorizontal: 8, borderRadius: 11, flexDirection: 'row', alignItems: 'center', gap: 6, backgroundColor: (dot ?? tone) + '18', borderWidth: 1, borderColor: (dot ?? tone) + '55'}}>
      {dot ? <View style={{width: 6, height: 6, borderRadius: 3, backgroundColor: dot}} /> : null}
      <Text style={{color: tone, fontSize: 11, fontWeight: '600'}}>{text}</Text>
    </View>
  );
}

export const Badge = ({text, color = T.cyan}: {text: string; color?: string}) => (
  <View style={{paddingHorizontal: 8, height: 20, borderRadius: 10, backgroundColor: color + '1f', borderWidth: 1, borderColor: color + '55', justifyContent: 'center'}}>
    <Text style={{color, fontSize: 10.5, fontWeight: '700'}}>{text}</Text>
  </View>
);

export const EmptyState = ({icon, title, body, children}: {icon: string; title: string; body: string; children?: React.ReactNode}) => (
  <View style={{padding: 16, alignItems: 'center', gap: 6}}>
    <Ico g={icon} size={22} color={T.muted} />
    <Text style={{color: T.text, fontSize: 13, fontWeight: '700', textAlign: 'center'}}>{title}</Text>
    <Text style={{color: T.text2, fontSize: 12, lineHeight: 18, textAlign: 'center'}}>{body}</Text>
    {children}
  </View>
);

/** Regular text button for dialogs and cards. */
export function Btn({label, onPress, tone = T.cyan, active, disabled, reason, icon}: {label: string; onPress?: () => void; tone?: string; active?: boolean; disabled?: boolean; reason?: string; icon?: string}) {
  const [hover, setHover] = useState(false);
  return (
    <View style={{zIndex: hover ? 70 : 1}}>
      <Pressable accessibilityRole="button" accessibilityLabel={label} accessibilityState={{disabled: !!disabled}} onPress={disabled ? undefined : press(onPress)} onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)}
        style={{height: 28, paddingHorizontal: 12, borderRadius: 4, flexDirection: 'row', gap: 6, alignItems: 'center', justifyContent: 'center', borderWidth: 1, opacity: disabled ? 0.5 : 1,
          backgroundColor: active ? tone + '26' : hover && !disabled ? T.hover : T.raised, borderColor: active ? tone : T.border}}>
        {icon ? <Ico g={icon} size={13} color={active ? tone : T.text} /> : null}
        <Text style={{color: active ? tone : T.text, fontSize: 12, fontWeight: '600'}}>{label}</Text>
      </Pressable>
      {hover && disabled && reason ? <Tip text={label} reason={reason} /> : null}
    </View>
  );
}

/** Draggable divider. `onResize` receives the size change since the drag began; the parent clamps. */
export function Splitter({dir, onStart, onResize}: {dir: 'v' | 'h'; onStart: () => void; onResize: (delta: number) => void}) {
  const [hot, setHot] = useState(false);
  const cb = useRef({onStart, onResize});
  cb.current = {onStart, onResize};
  const pr = useRef(PanResponder.create({
    onStartShouldSetPanResponder: () => true, onMoveShouldSetPanResponder: () => true, onPanResponderTerminationRequest: () => false,
    onPanResponderGrant: () => { setHot(true); cb.current.onStart(); },
    onPanResponderMove: (_e, g) => cb.current.onResize(dir === 'v' ? g.dx : g.dy),
    onPanResponderRelease: () => setHot(false), onPanResponderTerminate: () => setHot(false),
  })).current;
  return (
    <View accessibilityLabel={dir === 'v' ? 'Resize panel width' : 'Resize panel height'} {...pr.panHandlers} onPointerEnter={() => setHot(true)} onPointerLeave={() => setHot(false)}
      style={dir === 'v' ? {width: 5, backgroundColor: hot ? T.borderActive : 'transparent'} : {height: 5, backgroundColor: hot ? T.borderActive : 'transparent'}} />
  );
}

export type MenuItem = {label: string; hint?: string; onPress?: () => void; disabled?: boolean; reason?: string; divider?: boolean; check?: boolean; icon?: string; children?: MenuItem[]; header?: boolean};

/** A menu column. Items with `children` open a submenu to the right on hover (nested menus as in the context menus of DCC tools). */
export function MenuList({items, onClose, width = 250}: {items: MenuItem[]; onClose: () => void; width?: number}) {
  const [hot, setHot] = useState(-1);
  return (
    <View style={{width, padding: 4, borderRadius: 6, backgroundColor: T.raised, borderWidth: 1, borderColor: T.border, boxShadow: '0 10px 28px #000000b0'} as any}>
      {items.map((it, i) => it.divider ? <View key={i} style={{height: 1, backgroundColor: T.border, marginVertical: 4}} /> : it.header ? (
        <Text key={i} style={{color: T.muted, fontSize: 10.5, fontWeight: '700', letterSpacing: 0.6, paddingHorizontal: 8, paddingVertical: 4}}>{it.label.toUpperCase()}</Text>
      ) : (
        <View key={i} style={{zIndex: hot === i ? 5 : 1}}>
          <Pressable accessibilityRole="menuitem" accessibilityLabel={it.label} accessibilityState={{disabled: !!it.disabled, expanded: it.children ? hot === i : undefined}}
            onHoverIn={() => setHot(i)}
            onPress={it.disabled || it.children ? undefined : () => { onClose(); it.onPress?.(); focusViewport.fn(); }}
            style={{minHeight: 28, paddingVertical: 3, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 6, borderRadius: 4, opacity: it.disabled ? 0.55 : 1, backgroundColor: hot === i && !it.disabled ? T.hover : 'transparent'}}>
            <View style={{width: 22}}>{it.check ? <Ico g={G.check} size={12} color={T.cyan} /> : it.icon ? <Ico g={it.icon} size={13} color={T.text2} /> : null}</View>
            <View style={{flex: 1}}>
              <Text style={{color: T.text, fontSize: 12.5}}>{it.label}</Text>
              {it.disabled && it.reason ? <Text style={{color: T.orange, fontSize: 10.5}}>{it.reason}</Text> : null}
            </View>
            {it.hint ? <Text style={{color: T.muted, fontSize: 11}}>{it.hint}</Text> : null}
            {it.children ? <Ico g={G.right} size={10} color={T.muted} /> : null}
          </Pressable>
          {it.children && hot === i ? <View style={{position: 'absolute', left: width - 12, top: -5}}><MenuList items={it.children} onClose={onClose} width={width} /></View> : null}
        </View>
      ))}
    </View>
  );
}

/** Menu anchored at window coordinates (x from the left, or from the right when `right`). Rendered at the root, above the native viewport. */
export function MenuPopover({x, y, items, onClose, right, width}: {x: number; y: number; items: MenuItem[]; onClose: () => void; right?: boolean; width?: number}) {
  return <View style={{position: 'absolute', top: y, ...(right ? {right: x} : {left: x}), zIndex: 95}}><MenuList items={items} onClose={onClose} width={width} /></View>;
}

/** Flat panel tab: text with an underline when active (docked editors), not a pill. */
export function PanelTab({label, on, onPress, disabled, reason, a11y}: {label: string; on: boolean; onPress: () => void; disabled?: boolean; reason?: string; a11y?: string}) {
  const [hover, setHover] = useState(false);
  return (
    <View style={{zIndex: hover ? 70 : 1}}>
      <Pressable accessibilityRole="tab" accessibilityLabel={a11y ?? `${label} tab`} accessibilityState={{selected: on, disabled: !!disabled}} onPress={disabled ? undefined : press(onPress)} onHoverIn={() => setHover(true)} onHoverOut={() => setHover(false)}
        style={{height: 28, paddingHorizontal: 10, justifyContent: 'center', borderBottomWidth: 2, borderBottomColor: on ? T.cyan : 'transparent', backgroundColor: hover && !on && !disabled ? T.hover : 'transparent', opacity: disabled ? 0.5 : 1}}>
        <Text style={{color: on ? T.text : T.text2, fontSize: 12, fontWeight: on ? '600' : '400'}}>{label}</Text>
      </Pressable>
      {hover && disabled && reason ? <Tip text={label} reason={reason} /> : null}
    </View>
  );
}
