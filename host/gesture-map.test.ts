import { test, expect } from 'bun:test';
import { gestureChoices } from './gesture-map';
test('nod and shake map to visible meanings, not button order', () => {
  const m = gestureChoices(['否 (default)', '是']);
  expect(m.mode).toBe('yesno'); expect(m.index('yes')).toBe(1); expect(m.index('no')).toBe(0);
  expect(m.index('finger1')).toBeUndefined();
});
test('ordinary questions require a numbered finger choice in range', () => {
  const m = gestureChoices(['茶','水','咖啡']);
  expect(['finger1','finger2','finger3'].map(g => m.index(g))).toEqual([0,1,2]);
  expect(m.index('yes')).toBeUndefined(); expect(m.index('no')).toBeUndefined();
  expect(gestureChoices(['No', 'not yet']).mode).toBe('choices');
  expect(gestureChoices(['茶','水']).index('finger3')).toBeUndefined();
});
