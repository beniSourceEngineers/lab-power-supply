function [voltageSetpoint, enable, opmode, currentSetpoint, txData, txValid, recCommand] = ...
    sciProtocol(voltageMeasured, currentMeasured, status, rec)
%#codegen
% SCI protocol, see doc/sci_protocol.md and doc/transient_recorder.md §3.1.
% Source of the MATLAB Function block LabPSU_CPU02/SciProtocol/sciProtocol,
% copied into the model by simulink_full/scripts/add_transient_recorder.m.
%
% Frame (12 bytes, little-endian): A5 5A | cmd(2) | key(2) | value(4) | 5A A5
% Runs at Com_ipcTs. Pops bytes from the ring buffer into a sliding
% 12-byte window and answers at most one frame per call (the 12-byte
% response fits into the 16-byte SCI TX FIFO). Only this function
% writes sciRxTail (single consumer).
%
% Transient recorder: rec is the recorder status from CPU1 (TrecStatus),
% recCommand goes to CPU1 (TrecCommand); only this management goes over IPC.
% REC_DATA reads the buffer directly at rec.bufferAddress: GSx RAM owned by
% CPU1, which CPU2 may read (not write). See control/subsystems/trec_gsram.h.
global sciRxBuf sciRxHead sciRxTail  % Data Store Memory
persistent win vSet iSet en om recCmd recSeq recOffset
incDir = coder.const(feval('fileparts', feval('which', 'trec_gsram.h')));
coder.updateBuildInfo('addIncludePaths', incDir);
coder.cinclude('trec_gsram.h');
if isempty(win)
    win = zeros(12, 1, 'uint16');
    vSet = single(0);
    iSet = single(0);
    en = uint16(0);
    om = uint16(0);
    recCmd = uint16(0);
    recSeq = uint16(0);
    recOffset = uint32(0);
end
mask = uint16(63);
txData = zeros(12, 1, 'uint8');
txValid = false;
% Snapshot of the head: bytes received after this are handled next call.
head = sciRxHead;
while sciRxTail ~= head && ~txValid
    b = sciRxBuf(sciRxTail + 1);
    sciRxTail = bitand(sciRxTail + uint16(1), mask);
    win(1:11) = win(2:12);
    win(12) = b;
    if win(1) == 0xA5u16 && win(2) == 0x5Au16 && win(11) == 0x5Au16 && win(12) == 0xA5u16
        cmd   = bitor(uint16(win(3)), bitshift(uint16(win(4)), 8));
        key   = bitor(uint16(win(5)), bitshift(uint16(win(6)), 8));
        value = bitor(bitor(uint32(win(7)), bitshift(uint32(win(8)), 8)), ...
                      bitor(bitshift(uint32(win(9)), 16), bitshift(uint32(win(10)), 24)));
        err = uint32(0);
        respCmd = uint16(0);
        respValue = uint32(0);
        if cmd == 0x0001u16  % READ
            respCmd = 0x8001u16;
            switch key
                case 0x0001u16, respValue = typecast(vSet, 'uint32');
                case 0x0002u16, respValue = typecast(iSet, 'uint32');
                case 0x0003u16, respValue = uint32(en);
                case 0x0004u16, respValue = uint32(om);
                case 0x0010u16, respValue = uint32(recCmd);
                case 0x0011u16, respValue = recOffset;
                case 0x0101u16, respValue = typecast(single(voltageMeasured), 'uint32');
                case 0x0102u16, respValue = typecast(single(currentMeasured), 'uint32');
                case 0x0103u16, respValue = uint32(status);
                case 0x0110u16, respValue = uint32(rec.state);
                case 0x0111u16, respValue = rec.sampleCount;
                case 0x0112u16, respValue = uint32(rec.numChannels);
                case 0x0113u16, respValue = rec.depth;
                case 0x0114u16, respValue = typecast(rec.samplePeriod, 'uint32');
                case 0x0115u16, respValue = uint32(rec.storageType);
                case {0x0118u16, 0x0119u16, 0x011Au16, 0x011Bu16, ...
                      0x011Cu16, 0x011Du16, 0x011Eu16, 0x011Fu16}
                    respValue = typecast(rec.fullScale(key - 0x0117u16), 'uint32');
                case 0x0120u16  % REC_DATA: two words at recOffset
                    if rec.state ~= uint16(2)
                        err = uint32(5);  % not DONE: buffer not frozen
                    elseif recOffset >= rec.bufferWords
                        err = uint32(4);  % past the end
                    elseif rec.bufferAddress < uint32(49152) || ...       % 0xC000, GS0
                           rec.bufferAddress + rec.bufferWords > uint32(114688)  % 0x1C000, end of GS15
                        err = uint32(6);  % buffer not in GSx RAM: CPU2 cannot read it
                    else
                        lo = uint16(0);
                        hi = uint16(0);
                        if coder.target('Rtw')
                            lo = coder.ceval('trec_read_word', rec.bufferAddress + recOffset);
                            if recOffset + uint32(1) < rec.bufferWords
                                hi = coder.ceval('trec_read_word', rec.bufferAddress + recOffset + uint32(1));
                            end
                        end
                        respValue = bitor(uint32(lo), bitshift(uint32(hi), 16));
                        recOffset = recOffset + uint32(2);
                    end
                otherwise,   err = uint32(2);  % unknown key
            end
        elseif cmd == 0x0002u16  % WRITE
            respCmd = 0x8002u16;
            respValue = value;
            f = typecast(value, 'single');
            switch key
                case 0x0001u16
                    if isfinite(f) && f >= 0
                        vSet = f;
                    else
                        err = uint32(4);
                    end
                case 0x0002u16
                    if isfinite(f) && f >= 0
                        iSet = f;
                    else
                        err = uint32(4);
                    end
                case 0x0003u16  % 0 = off, 1 = on
                    if value <= 1
                        en = uint16(value);
                    else
                        err = uint32(4);
                    end
                case 0x0004u16  % 1 = closed loop, 2 = open loop, 3 = reserved, others don't care
                    if value <= 65535
                        om = uint16(value);
                    else
                        err = uint32(4);
                    end
                case 0x0010u16  % REC_CONTROL: 1 = START, 2 = ABORT
                    if value == 1 || value == 2
                        recCmd = uint16(value);
                        recSeq = recSeq + uint16(1);
                    else
                        err = uint32(4);
                    end
                case 0x0011u16  % REC_READ_OFFSET, even
                    if mod(value, uint32(2)) == 0
                        recOffset = value;
                    else
                        err = uint32(4);
                    end
                case {0x0101u16, 0x0102u16, 0x0103u16, 0x0110u16, 0x0111u16, ...
                      0x0112u16, 0x0113u16, 0x0114u16, 0x0115u16, 0x0118u16, 0x0119u16, ...
                      0x011Au16, 0x011Bu16, 0x011Cu16, 0x011Du16, 0x011Eu16, ...
                      0x011Fu16, 0x0120u16}
                    err = uint32(3);  % read-only
                otherwise
                    err = uint32(2);  % unknown key
            end
        else
            err = uint32(1);  % unknown command
        end
        if err ~= 0
            respCmd = 0x80FFu16;
            respValue = err;
        end
        txData(1)  = uint8(0xA5);
        txData(2)  = uint8(0x5A);
        txData(3)  = uint8(bitand(respCmd, uint16(255)));
        txData(4)  = uint8(bitshift(respCmd, -8));
        txData(5)  = uint8(bitand(key, uint16(255)));
        txData(6)  = uint8(bitshift(key, -8));
        for k = 0:3
            txData(7 + k) = uint8(bitand(bitshift(respValue, -8 * k), uint32(255)));
        end
        txData(11) = uint8(0x5A);
        txData(12) = uint8(0xA5);
        txValid = true;
        win(:) = 0;
    end
end
voltageSetpoint = vSet;
enable = en;
opmode = om;
currentSetpoint = iSet;
recCommand.cmd = recCmd;
recCommand.cmdSeq = recSeq;
