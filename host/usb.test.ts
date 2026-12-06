import { expect, test } from 'bun:test';
import { decodeUsb } from './usb';
const response = (status: number, index: null | number) => JSON.stringify({ ok: true, status: 'succeeded', device_id: 'board-a', response: { payload_base64: Buffer.from(JSON.stringify({status,index})).toString('base64') } });
test('wired reply belongs to selected device and current question', () => {
  expect(decodeUsb(response(200, 0), 'board-a')).toBe(0);
  expect(decodeUsb(response(200, null), 'board-a')).toBeNull();
  expect(() => decodeUsb(response(404, null), 'board-a')).toThrow();
  expect(() => decodeUsb(response(200, 0), 'board-b')).toThrow();
});
