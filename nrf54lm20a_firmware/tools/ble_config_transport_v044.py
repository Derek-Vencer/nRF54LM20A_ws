"""Windows 11 paired BLE GATT transport for the keyboard Raw API.
No scanning/pairing; signed DFU has a dedicated encrypted channel. A timeout is never retried.
"""
import asyncio
import time
import uuid

CFG_SERVICE = uuid.UUID("8a7d0001-54a0-4c20-9b71-4d32304b4244")
CFG_WRITE = uuid.UUID("8a7d0002-54a0-4c20-9b71-4d32304b4244")
CFG_READ = uuid.UUID("8a7d0003-54a0-4c20-9b71-4d32304b4244")
CFG_EVENTS = uuid.UUID("8a7d0004-54a0-4c20-9b71-4d32304b4244")
CFG_FAST = uuid.UUID("8a7d0005-54a0-4c20-9b71-4d32304b4244")
DFU_WRITE = uuid.UUID("8a7d0006-54a0-4c20-9b71-4d32304b4244")
DFU_READ = uuid.UUID("8a7d0007-54a0-4c20-9b71-4d32304b4244")
FAST_READS = frozenset((1,2,4,0x68,0x69,0x6a,0x6b,0x70,0x71,0x72,0xc0,0xc3,0xc4,0xc7))


class BleConfigTransport:
    bluetooth = True
    diagnostic = False

    def __init__(self, slot, error):
        self.error = error
        self.slot = slot
        self.serial = None
        self.product = f"nRF54LM20A Keyboard BT{slot}"
        self.seq = 0; self.dfu_write = self.dfu_read = None
        self.next_events = 0;self.fast_char=None;self.fast_token=None;self.fast_queue=None;self.fast_enabled=False
        self.device = self.service = self.write_char = self.read_char = self.event_char = self.bas_service = self.bas_char = None
        self.loop = asyncio.new_event_loop()
        try:
            self.loop.run_until_complete(asyncio.wait_for(self._open(), 20))
        except Exception as exc:
            self.close()
            raise error(f"Bluetooth BT{slot}: {exc}. Pair keyboard in Windows first.") from exc

    async def _open(self):
        from winrt.windows.devices.bluetooth import BluetoothLEDevice, BluetoothCacheMode
        from winrt.windows.devices.enumeration import DeviceInformation
        from winrt.windows.devices.bluetooth.genericattributeprofile import GattCommunicationStatus
        self.uncached = BluetoothCacheMode.UNCACHED
        self.success = GattCommunicationStatus.SUCCESS
        selector = BluetoothLEDevice.get_device_selector_from_pairing_state(True)
        devices = await DeviceInformation.find_all_async_aqs_filter(selector)
        matches = [d for d in devices if d.name.casefold() == self.product.casefold()]
        if len(matches) != 1:
            raise RuntimeError(f"Expected one paired {self.product}, found {len(matches)}. Remove stale Windows pairings.")
        self.device = await BluetoothLEDevice.from_id_async(matches[0].id)
        if self.device is None:
            raise RuntimeError("Windows could not open paired BLE device")
        self.serial = str(self.device.bluetooth_address)
        result = await self.device.get_gatt_services_for_uuid_with_cache_mode_async(CFG_SERVICE, self.uncached)
        if result.status != self.success or len(result.services) != 1:
            raise RuntimeError("Configuration service unavailable; switch to matching wireless channel and use FW v0.3.0.36")
        self.service = result.services[0]
        async def characteristic(uid):
            result = await self.service.get_characteristics_for_uuid_with_cache_mode_async(uid, self.uncached)
            if result.status != self.success or len(result.characteristics) != 1:
                raise RuntimeError("Missing BLE configuration characteristic")
            return result.characteristics[0]
        self.write_char = await characteristic(CFG_WRITE)
        self.read_char = await characteristic(CFG_READ)
        self.event_char = await characteristic(CFG_EVENTS)
        try:
            self.dfu_write=await characteristic(DFU_WRITE)
            self.dfu_read=await characteristic(DFU_READ)
        except Exception:
            self.dfu_write=self.dfu_read=None
        # Optional characteristic: legacy v36 remains compatible. Negotiate only
        # before any fast RPC; after an uncertain request, never auto-retry.
        try:
            from winrt.windows.devices.bluetooth.genericattributeprofile import GattClientCharacteristicConfigurationDescriptorValue
            fast=await characteristic(CFG_FAST)
            self.fast_char=fast;self.fast_queue=asyncio.Queue(maxsize=8)
            self.fast_token=fast.add_value_changed(self._notification)
            status=await fast.write_client_characteristic_configuration_descriptor_async(GattClientCharacteristicConfigurationDescriptorValue.NOTIFY)
            self.fast_enabled=status==self.success
        except Exception:
            self.fast_enabled=False
        if not self.fast_enabled:self._remove_fast_handler()

    def _remove_fast_handler(self):
        if self.fast_char is not None and self.fast_token is not None:
            try:self.fast_char.remove_value_changed(self.fast_token)
            except Exception:pass
        self.fast_token=None

    def _notification(self,sender,args):
        try:
            from winrt.windows.storage.streams import DataReader
            reader=DataReader.from_buffer(args.characteristic_value)
            frame=bytes(reader.read_byte() for _ in range(reader.unconsumed_buffer_length))
            self.loop.call_soon_threadsafe(self._enqueue_notification,frame)
        except Exception:pass

    def _enqueue_notification(self,frame):
        if self.fast_queue is not None and not self.fast_queue.full():self.fast_queue.put_nowait(frame)

    def fast_mtu(self):
        try:return int(self.service.session.max_pdu_size)
        except Exception:return 23

    async def _fast_rpc(self,cmd,args):
        payload=bytes((0xfa,cmd,*args))
        if len(payload)>32:raise RuntimeError("Request too long")
        payload=payload.ljust(32,b"\0")
        self.seq=self.seq%255+1;seq=self.seq
        while not self.fast_queue.empty():self.fast_queue.get_nowait()
        if self.fast_mtu()>=37:
            await self._write(bytes((seq,3))+payload,self.fast_char)
        else:
            await self._write(bytes((seq,0))+payload[:16],self.fast_char)
            await self._write(bytes((seq,1))+payload[16:],self.fast_char)
        frame=await self.fast_queue.get()
        if len(frame) not in (20,36) or frame[0]!=seq or frame[3]!=0:
            raise RuntimeError("Invalid fast response sequence/length")
        if frame[1]==3:raise RuntimeError(f"Fast FA {cmd:02X} rejected rc={int.from_bytes(frame[4:8],'little',signed=True)}")
        if frame[1]!=1:raise RuntimeError("Unexpected fast reply status")
        if len(frame)==36 and frame[2]==2:return frame[4:]
        if len(frame)!=20 or frame[2]!=0:raise RuntimeError("Missing fast response part 1")
        second=await self.fast_queue.get()
        if len(second)!=20 or second[:4]!=bytes((seq,1,1,0)):raise RuntimeError("Missing fast response part 2")
        return frame[4:]+second[4:]

    async def _write(self, payload, characteristic=None):
        from winrt.windows.storage.streams import DataWriter
        from winrt.windows.devices.bluetooth.genericattributeprofile import GattWriteOption
        writer = DataWriter()
        for b in payload:
            writer.write_byte(b)
        buf = writer.detach_buffer()
        status = await (characteristic or self.write_char).write_value_with_option_async(buf, GattWriteOption.WRITE_WITH_RESPONSE)
        if status != self.success:
            raise RuntimeError(f"GATT write status {status}")

    async def _read(self, characteristic=None):
        from winrt.windows.storage.streams import DataReader
        result = await (characteristic or self.read_char).read_value_with_cache_mode_async(self.uncached)
        if result.status != self.success:
            raise RuntimeError(f"GATT read status {result.status}")
        reader = DataReader.from_buffer(result.value)
        return bytes(reader.read_byte() for _ in range(reader.unconsumed_buffer_length))

    def dfu_chunk(self):
        if self.dfu_write is None:return 16
        return max(16,min(224,((self.fast_mtu()-12)//16)*16))

    async def _dfu_rpc(self,cmd,args):
        payload=bytes((0xfa,cmd,*args))
        if self.dfu_write is None or self.dfu_read is None:
            raise RuntimeError("BLE DFU unavailable; install v0.3.0.39 or later by USB")
        if len(payload)>231:raise RuntimeError("DFU frame too long")
        self.seq=self.seq%255+1;seq=self.seq
        if len(payload)+5<=self.fast_mtu() and self.fast_mtu()>=37:
            await self._write(bytes((seq,3))+payload,self.dfu_write)
        else:
            if len(payload)>32:raise RuntimeError("MTU changed; reconnect, do not retry")
            payload=payload.ljust(32,b"\0")
            await self._write(bytes((seq,0))+payload[:16],self.dfu_write)
            await self._write(bytes((seq,1))+payload[16:],self.dfu_write)
        while True:
            frame=await self._read(self.dfu_read)
            if len(frame)!=20 or frame[0]!=seq:raise RuntimeError("DFU response sequence mismatch")
            if frame[1]:break
            await asyncio.sleep(.015)
        if frame[1:4]!=bytes((1,0,0)):raise RuntimeError("DFU request refused")
        await self._write(bytes((seq,2)),self.dfu_write)
        second=await self._read(self.dfu_read)
        if len(second)!=20 or second[:4]!=bytes((seq,1,1,0)):raise RuntimeError("Missing DFU response part 2")
        return frame[4:]+second[4:]

    async def _rpc(self, cmd, args, reply):
        if 0xD0<=cmd<=0xD8 and self.dfu_write is not None:
            if not reply:raise RuntimeError("DFU requires a validated reply")
            return await self._dfu_rpc(cmd,args)
        if 0xD1 <= cmd <= 0xD8:
            raise RuntimeError("Firmware Update requires USB")
        if getattr(self,"fast_enabled",False) and reply and (cmd in FAST_READS or cmd==3 and not args):
            return await self._fast_rpc(cmd,args)
        payload = bytes((0xFA, cmd, *args))
        if len(payload) > 32:
            raise RuntimeError("Request too long")
        payload = payload.ljust(32, b"\x00")
        self.seq = self.seq % 255 + 1
        seq = self.seq
        await self._write(bytes((seq, 0)) + payload[:16])
        await self._write(bytes((seq, 1)) + payload[16:])
        while True:
            frame = await self._read()
            if len(frame) != 20:
                raise RuntimeError("Invalid BLE response length")
            if frame[0] != seq:
                raise RuntimeError("Lost BLE transaction; reconnect")
            if frame[1] != 0:
                break
            await asyncio.sleep(0.025)
        if frame[1] == 3:
            raise RuntimeError(f"Firmware rejected FA {cmd:02X}: rc={int.from_bytes(frame[4:8], 'little', signed=True)}")
        if not reply:
            if frame[1] != 2:
                raise RuntimeError("Unexpected reply to no-response command")
            return None
        if frame[1:4] != bytes((1, 0, 0)):
            raise RuntimeError("Unexpected response status")
        await self._write(bytes((seq, 2)))
        second = await self._read()
        if len(second) != 20 or second[:4] != bytes((seq, 1, 1, 0)):
            raise RuntimeError("Missing second BLE response fragment")
        return frame[4:] + second[4:]

    def rpc(self, cmd, args=(), reply=True, timeout=1800):
        # ATT round trips are slower than USB; never resend after timeout.
        try:
            return self.loop.run_until_complete(asyncio.wait_for(
                self._rpc(cmd, args, reply), max(5, timeout / 1000)))
        except Exception as exc:
            raise self.error(f"BLE FA {cmd:02X}: {exc or type(exc).__name__}. Reconnect before retrying.") from exc

    async def _events(self, limit):
        packets=[]
        for _ in range(min(4, limit)):
            frame=await self._read(self.event_char)
            if len(frame)!=20 or frame[0]>4:
                raise RuntimeError("Invalid BLE test-event report")
            if frame[1]:
                packets.append(b'[HOST] WARN BLE test event queue overflow'.ljust(64,b'\0'))
            for i in range(frame[0]):
                typ,a,b,d=frame[4+4*i:8+4*i]
                if typ==1 and a<=16 and b<=7 and d<=1:
                    line=f"[MATRIX_RAW] {'PRESS' if d else 'RELEASE'} R{a} S{b}"
                elif typ==2 and a<=1 and b<=1:
                    line=f"[ENCODER] ENC{a+1} DIR={'CW' if b else 'CCW'} STEP={'+' if b else '-'}1"
                else:
                    raise RuntimeError("Invalid BLE physical test event")
                packets.append(line.encode('ascii').ljust(64,b'\0'))
            if not frame[2]:break
        return packets

    def debug_packets(self, limit=32):
        # Translate genuine queued physical events for the existing App decoder.
        # Full verbose diagnostic output remains on RTT/USB.
        now=time.monotonic()
        if now<self.next_events or self.event_char is None:return ()
        self.next_events=now+.04
        try:
            return self.loop.run_until_complete(asyncio.wait_for(self._events(limit),5))
        except Exception as exc:
            raise self.error(f"BLE test-event read failed: {exc}") from exc

    async def _battery_level(self):
        if self.bas_char is None:
            result = await self.device.get_gatt_services_for_uuid_with_cache_mode_async(uuid.UUID("0000180f-0000-1000-8000-00805f9b34fb"), self.uncached)
            if result.status != self.success or len(result.services)!=1:return None
            self.bas_service=result.services[0]
            result=await self.bas_service.get_characteristics_for_uuid_with_cache_mode_async(uuid.UUID("00002a19-0000-1000-8000-00805f9b34fb"),self.uncached)
            if result.status!=self.success or len(result.characteristics)!=1:return None
            self.bas_char=result.characteristics[0]
        value=await self._read(self.bas_char)
        return value[0] if len(value)==1 and value[0]<=100 else None

    def battery_level(self):
        # BAS is optional: failure must not interrupt PWR01 recording.
        try:return self.loop.run_until_complete(asyncio.wait_for(self._battery_level(),3))
        except Exception:return None

    def close(self):
        self._remove_fast_handler()
        for obj in (self.bas_service, self.service, self.device):
            if obj is not None:
                try:
                    obj.close()
                except Exception:
                    pass
        if not self.loop.is_closed():
            self.loop.close()