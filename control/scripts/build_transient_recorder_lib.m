function build_transient_recorder_lib()
%BUILD_TRANSIENT_RECORDER_LIB Create control/subsystems/TransientRecorderLib.slx.
%   The library holds one masked block, "Transient Recorder", see
%   doc/transient_recorder.md. Run this script after changing the block;
%   the .slx is generated, do not edit it by hand.
%
%   The bus types TrecCommand and TrecStatus are not stored in the library:
%   the model that uses the block provides them (ipc.sldd, see
%   simulink_full/scripts/add_transient_recorder.m).

libName = 'TransientRecorderLib';
outDir = fullfile(fileparts(fileparts(mfilename('fullpath'))), 'subsystems');
outFile = fullfile(outDir, [libName '.slx']);

if bdIsLoaded(libName)
    close_system(libName, 0);
end
if isfile(outFile)
    delete(outFile);
end

new_system(libName, 'Library');
blk = [libName '/Transient Recorder'];
add_block('simulink/Ports & Subsystems/Subsystem', blk, 'Position', [100 100 260 180]);
delete_line(blk, 'In1/1', 'Out1/1');
delete_block([blk '/In1']);
delete_block([blk '/Out1']);

add_block('simulink/Sources/In1', [blk '/signals'], 'Position', [40 48 70 62], ...
    'OutDataTypeStr', 'single', 'PortDimensions', 'NumChannels');
add_block('simulink/Sources/In1', [blk '/command'], 'Position', [40 98 70 112], ...
    'OutDataTypeStr', 'Bus: TrecCommand', 'BusOutputAsStruct', 'on');
add_block('simulink/User-Defined Functions/MATLAB Function', [blk '/trecStep'], ...
    'Position', [140 40 300 120]);
add_block('simulink/Sinks/Out1', [blk '/status'], 'Position', [380 73 410 87], ...
    'OutDataTypeStr', 'Bus: TrecStatus');

configureChart([blk '/trecStep']);

add_line(blk, 'signals/1', 'trecStep/1');
add_line(blk, 'command/1', 'trecStep/2');
add_line(blk, 'trecStep/1', 'status/1');

% Mask
m = Simulink.Mask.create(blk);
m.Type = 'Transient Recorder';
m.Description = sprintf([ ...
    'Records NumChannels signals for Depth samples (every Decimation-th call) ' ...
    'into an int16 buffer, started by a command from CPU2. After DONE the ' ...
    'buffer is read in 64-word chunks through the status bus.\n\n' ...
    'Place it in the ISR that computes the signals. ' ...
    'See doc/transient_recorder.md.']);
m.addParameter('Name', 'NumChannels', 'Prompt', 'Number of channels (1..8)', ...
    'Value', '2', 'Evaluate', 'on', 'Tunable', 'off');
m.addParameter('Name', 'Depth', 'Prompt', 'Samples per channel', ...
    'Value', '10000', 'Evaluate', 'on', 'Tunable', 'off');
m.addParameter('Name', 'Decimation', 'Prompt', 'Record every k-th call', ...
    'Value', '1', 'Evaluate', 'on', 'Tunable', 'off');
m.addParameter('Name', 'StorageType', 'Prompt', 'Storage type', 'Type', 'popup', ...
    'TypeOptions', {'int16', 'single'}, 'Value', 'int16', 'Evaluate', 'off', 'Tunable', 'off');
m.addParameter('Name', 'FullScale', 'Prompt', 'Full scale per channel (value of int16 32767, int16 only)', ...
    'Value', '[50 20]', 'Evaluate', 'on', 'Tunable', 'off');
m.addParameter('Name', 'CallPeriod', 'Prompt', 'Period of the calling ISR (s)', ...
    'Value', '1e-4', 'Evaluate', 'on', 'Tunable', 'off');
m.Initialization = sprintf([ ...
    'WordsPerValue = 1 + strcmp(StorageType, ''single'');  % used by trecStep\n' ...
    'assert(NumChannels >= 1 && NumChannels <= 8 && NumChannels == fix(NumChannels), ''Transient Recorder: NumChannels must be 1..8'');\n' ...
    'assert(Depth >= 1 && Depth == fix(Depth), ''Transient Recorder: Depth must be a positive integer'');\n' ...
    'assert(NumChannels * Depth * WordsPerValue <= 32767, ''Transient Recorder: buffer must be <= 32767 words (C28x: array index is a 16-bit int)'');\n' ...
    'assert(Decimation >= 1 && Decimation <= 65535 && Decimation == fix(Decimation), ''Transient Recorder: Decimation must be 1..65535'');\n' ...
    'assert(numel(FullScale) == NumChannels && all(FullScale > 0), ''Transient Recorder: FullScale needs NumChannels positive values'');\n' ...
    'assert(CallPeriod > 0, ''Transient Recorder: CallPeriod must be > 0'');']);
m.Display = sprintf([ ...
    'disp(sprintf(''Transient Recorder\\n%%d ch x %%d %%s\\n%%.3g s'', NumChannels, Depth, StorageType, Depth*Decimation*CallPeriod));\n' ...
    'port_label(''input'', 1, ''signals''); port_label(''input'', 2, ''command''); port_label(''output'', 1, ''status'');']);
set_param(blk, 'BackgroundColor', 'lightBlue');

set_param(libName, 'EnableLBRepository', 'on');
save_system(libName, outFile);
close_system(libName);
fprintf('Saved %s\n', outFile);
end

function configureChart(path)
rt = sfroot;
chart = rt.find('-isa', 'Stateflow.EMChart', 'Path', path);
chart.Script = chartScript();
% Index and counter arithmetic cannot overflow (count <= Depth,
% decim < Decimation <= 65535): no saturation code in the ISR.
chart.SaturateOnIntegerOverflow = false;

x = chart.find('Name', 'x');
x.DataType = 'single';

cmd = chart.find('Name', 'command');
cmd.DataType = 'Bus: TrecCommand';

status = chart.find('Name', 'status');
status.DataType = 'Bus: TrecStatus';

names = {'NumChannels', 'Depth', 'Decimation', 'FullScale', 'CallPeriod', 'WordsPerValue'};
for k = 1:numel(names)
    d = chart.find('Name', names{k});
    d.Scope = 'Parameter';
    d.Tunable = false;
end
end

function s = chartScript()
s = strjoin({ ...
'function status = trecStep(x, command, NumChannels, Depth, Decimation, FullScale, CallPeriod, WordsPerValue)'
'%#codegen'
'% Transient recorder, see doc/transient_recorder.md.'
'% Runs in the ISR that computes x. States: 0 IDLE, 1 RECORDING, 2 DONE.'
'% Buffer: 16-bit words, interleaved by sample: value i*N + c = sample i of'
'% channel c. WordsPerValue 1: int16 scaled by FullScale. WordsPerValue 2:'
'% IEEE single, low word first (C28x and host are little-endian).'
'% Parameters are not tunable: they size the buffer and fold to constants.'
''
'CHUNK = 64;'
'NONE = uint32(4294967295);'
'nCh = uint32(NumChannels);'
'W = uint32(WordsPerValue);'
'total = uint32(NumChannels * Depth * WordsPerValue);   % words'
'gain = single(32767 ./ FullScale(:));       % constant, computed at build time'
'fullScale8 = zeros(8, 1, ''single'');'
'fullScale8(1:NumChannels) = single(FullScale(:));'
''
'persistent buf state count decim lastSeq served chunk'
'if isempty(buf)'
'    buf = zeros(NumChannels * Depth * WordsPerValue, 1, ''uint16'');'
'    state = uint16(0);'
'    count = uint32(0);'
'    decim = uint16(0);'
'    lastSeq = command.cmdSeq;   % a command left in message RAM is not executed'
'    served = NONE;'
'    chunk = zeros(CHUNK, 1, ''uint16'');'
'end'
''
'% Commands: executed once per new cmdSeq.'
'if command.cmdSeq ~= lastSeq'
'    lastSeq = command.cmdSeq;'
'    if command.cmd == uint16(1)          % START'
'        state = uint16(1);'
'        count = uint32(0);'
'        decim = uint16(0);'
'    elseif command.cmd == uint16(2)      % ABORT'
'        state = uint16(0);'
'    end'
'end'
''
'% Capture'
'if state == uint16(1)'
'    decim = decim + uint16(1);'
'    if decim >= uint16(Decimation)'
'        decim = uint16(0);'
'        base = count * nCh * W;'
'        for c = 1:NumChannels'
'            if WordsPerValue == 1'
'                v = min(max(x(c) * gain(c), single(-32767)), single(32767));  % saturate, NaN -> -32767'
'                buf(base + uint32(c)) = typecast(int16(v), ''uint16'');   % rounds'
'            else'
'                w = typecast(single(x(c)), ''uint16'');'
'                buf(base + 2 * uint32(c) - 1) = w(1);'
'                buf(base + 2 * uint32(c)) = w(2);'
'            end'
'        end'
'        count = count + uint32(1);'
'        if count >= uint32(Depth)'
'            state = uint16(2);'
'        end'
'    end'
'end'
''
'% Readout: copy a chunk only in DONE and only when the requested offset changes.'
'if state ~= uint16(2)'
'    served = NONE;'
'elseif command.readOffset ~= served && command.readOffset < total'
'    served = command.readOffset;'
'    for k = 1:CHUNK'
'        idx = served + uint32(k);'
'        if idx <= total'
'            chunk(k) = buf(idx);'
'        else'
'            chunk(k) = uint16(0);'
'        end'
'    end'
'end'
''
'status.state = state;'
'status.numChannels = uint16(NumChannels);'
'status.storageType = uint16(WordsPerValue - 1);   % 0 int16, 1 single'
'status.sampleCount = count;'
'status.depth = uint32(Depth);'
'status.samplePeriod = single(CallPeriod * Decimation);'
'status.fullScale = fullScale8;'
'status.chunkBegin = served;'
'status.chunk = chunk;'
'status.chunkEnd = served;'
}, newline);
end
