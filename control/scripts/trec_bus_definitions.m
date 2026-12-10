function [TrecCommand, TrecStatus] = trec_bus_definitions()
%TREC_BUS_DEFINITIONS Bus objects of the transient recorder interface.
%   [TrecCommand, TrecStatus] = trec_bus_definitions() returns the two
%   Simulink.Bus objects described in doc/transient_recorder.md §2.2/§2.3.
%   The element order is the memory layout: keep chunkBegin, chunk and
%   chunkEnd together and in this order (seqlock, §2.3).

TrecCommand = Simulink.Bus;
TrecCommand.Description = 'Transient recorder command, CPU2 -> CPU1 (doc/transient_recorder.md)';
TrecCommand.Elements = [ ...
    el('cmd',        'uint16', 1, '0 = none, 1 = START, 2 = ABORT')
    el('cmdSeq',     'uint16', 1, 'incremented by CPU2 for every new command')
    el('readOffset', 'uint32', 1, 'word offset of the requested chunk')];

TrecStatus = Simulink.Bus;
TrecStatus.Description = 'Transient recorder status and data chunk, CPU1 -> CPU2 (doc/transient_recorder.md)';
TrecStatus.Elements = [ ...
    el('state',        'uint16', 1,  '0 = IDLE, 1 = RECORDING, 2 = DONE')
    el('numChannels',  'uint16', 1,  'number of channels N')
    el('storageType',  'uint16', 1,  '0 = int16 scaled by fullScale, 1 = single (2 words, low first)')
    el('sampleCount',  'uint32', 1,  'samples per channel recorded so far')
    el('depth',        'uint32', 1,  'samples per channel')
    el('samplePeriod', 'single', 1,  'time between two samples, s')
    el('fullScale',    'single', 8,  'physical value of int16 32767, per channel')
    el('chunkBegin',   'uint32', 1,  'word offset of chunk, 0xFFFFFFFF = none')
    el('chunk',        'uint16', 64, '64 raw buffer words from chunkBegin')
    el('chunkEnd',     'uint32', 1,  'equal to chunkBegin when the chunk is consistent')];
end

function e = el(name, type, dims, description)
e = Simulink.BusElement;
e.Name = name;
e.DataType = type;
e.Dimensions = dims;
e.Description = description;
end
