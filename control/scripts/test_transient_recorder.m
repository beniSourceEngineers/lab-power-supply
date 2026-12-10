function test_transient_recorder()
%TEST_TRANSIENT_RECORDER Simulation test of the Transient Recorder library block.
%   Builds a harness around TransientRecorderLib/Transient Recorder, starts a
%   recording, uploads the buffer chunk by chunk like CPU2 does (request an
%   offset, accept the chunk when chunkBegin == chunkEnd == offset) and checks
%   the uploaded data against the quantised input signals.
%   Runs once with int16 and once with single storage. Errors if a check fails.
for storage = {'int16', 'single'}
    runCase(storage{1});
end
end

function runCase(storage)
here = fileparts(mfilename('fullpath'));
addpath(here, fullfile(fileparts(here), 'subsystems'));

[TrecCommand, TrecStatus] = trec_bus_definitions(); %#ok<ASGLU>
assignin('base', 'TrecCommand', TrecCommand);
assignin('base', 'TrecStatus', TrecStatus);

Ts = 1e-4;
nCh = 2;
depth = 300;
decimation = 2;
fullScale = [50 20];
tStart = 0.0050;

mdl = 'trec_harness';
if bdIsLoaded(mdl), close_system(mdl, 0); end
new_system(mdl);
cleanup = onCleanup(@() close_system(mdl, 0));
set_param(mdl, 'SolverType', 'Fixed-step', 'Solver', 'FixedStepDiscrete', ...
    'FixedStep', num2str(Ts), 'StopTime', '0.2', 'SaveOutput', 'off', ...
    'SignalLogging', 'on', 'ReturnWorkspaceOutputs', 'on');

load_system('TransientRecorderLib');
rec = [mdl '/rec'];
add_block('TransientRecorderLib/Transient Recorder', rec, 'Position', [300 100 420 170], ...
    'NumChannels', num2str(nCh), 'Depth', num2str(depth), ...
    'Decimation', num2str(decimation), 'FullScale', mat2str(fullScale), ...
    'CallPeriod', num2str(Ts), 'StorageType', storage);
words = 1 + strcmp(storage, 'single');

% Signals: 50 Hz sine (40 V peak) and a ramp that saturates at full scale.
add_block('simulink/Sources/Digital Clock', [mdl '/clock'], 'SampleTime', num2str(Ts), ...
    'Position', [20 100 60 120]);
add_block('simulink/User-Defined Functions/MATLAB Function', [mdl '/signals'], ...
    'Position', [120 80 220 120]);
setScript([mdl '/signals'], strjoin({ ...
    'function x = signals(t)'
    'x = single([40 * sin(2 * pi * 50 * t); 1000 * t - 30]);'}, newline));

% CPU2 model: START once at tStart, then request chunks one after the other.
add_block('simulink/User-Defined Functions/MATLAB Function', [mdl '/cpu2'], ...
    'Position', [120 160 220 200]);
setScript([mdl '/cpu2'], strjoin({ ...
    'function command = cpu2(t, prev)'
    'persistent seq offset'
    'if isempty(seq), seq = uint16(0); offset = uint32(0); end'
    sprintf('if t >= %.10g && seq == 0, seq = uint16(1); end', tStart)
    'if prev.state == 2 && prev.chunkBegin == offset && prev.chunkEnd == offset'
    '    offset = offset + uint32(64);'
    'end'
    'command.cmd = uint16(1);'
    'command.cmdSeq = seq;'
    'command.readOffset = offset;'}, newline));
ch = sfroot().find('-isa', 'Stateflow.EMChart', 'Path', [mdl '/cpu2']);
ch.find('Name', 'prev').DataType = 'Bus: TrecStatus';
ch.find('Name', 'command').DataType = 'Bus: TrecCommand';

add_block('simulink/Discrete/Unit Delay', [mdl '/delay'], 'Position', [480 220 520 260], ...
    'SampleTime', num2str(Ts), 'InitialCondition', '0');
add_block('simulink/Sinks/Terminator', [mdl '/term'], 'Position', [480 120 500 140]);

add_line(mdl, 'clock/1', 'signals/1');
add_line(mdl, 'clock/1', 'cpu2/1');
add_line(mdl, 'signals/1', 'rec/1');
add_line(mdl, 'cpu2/1', 'rec/2');
hs = add_line(mdl, 'rec/1', 'term/1');
add_line(mdl, 'rec/1', 'delay/1');
add_line(mdl, 'delay/1', 'cpu2/2', 'autorouting', 'on');
set_param(hs, 'Name', 'status');
set_param(get_param(hs, 'SrcPortHandle'), 'DataLogging', 'on');
hx = get_param([mdl '/signals'], 'PortHandles');
set_param(hx.Outport(1), 'DataLogging', 'on');
set_param(get_param(hx.Outport(1), 'Line'), 'Name', 'x');

out = sim(mdl);
logs = out.logsout;
st = logs.getElement('status').Values;
x = logs.getElement('x').Values;

% Reassemble the upload the way CPU2 does.
total = nCh * depth * words;
data = zeros(total, 1, 'uint16');
got = false(total, 1);
b = st.chunkBegin.Data(:);
e = st.chunkEnd.Data(:);
c = squeeze(st.chunk.Data);
if size(c, 1) ~= 64, c = c.'; end
for k = 1:numel(b)
    if b(k) == e(k) && b(k) ~= intmax('uint32')
        idx = double(b(k)) + (1:64);
        keep = idx <= total;
        data(idx(keep)) = c(keep, k);
        got(idx(keep)) = true;
    end
end
assert(all(got), 'test_transient_recorder: upload incomplete (%d of %d words)', nnz(got), total);

% Expected: recording starts at the first call with t >= tStart, the first
% sample is taken at the Decimation-th call.
t = x.Time;
xv = squeeze(x.Data);
if size(xv, 1) ~= nCh, xv = xv.'; end
k0 = find(t >= tStart - Ts / 2, 1);
calls = k0 + decimation * (1:depth) - 1;
expected = zeros(nCh * depth, 1);
for i = 1:depth
    for ch = 1:nCh
        if words == 1
            v = double(single(xv(ch, calls(i))) * single(32767 / fullScale(ch)));
            expected((i - 1) * nCh + ch) = max(-32767, min(32767, round(v)));
        else
            expected((i - 1) * nCh + ch) = double(single(xv(ch, calls(i))));
        end
    end
end
if words == 1
    values = double(typecast(data, 'int16'));
else
    values = double(typecast(data, 'single'));   % low word first
end
err = max(abs(values - expected));
assert(err <= 1 && (words == 1 || err == 0), ...
    'test_transient_recorder(%s): data mismatch, max error %g', storage, err);
assert(st.storageType.Data(end) == words - 1, 'test_transient_recorder: wrong storageType');

final = numel(b);
assert(st.state.Data(final) == 2, 'test_transient_recorder: not DONE at the end');
assert(st.sampleCount.Data(final) == depth, 'test_transient_recorder: wrong sample count');
assert(abs(double(st.samplePeriod.Data(final)) - Ts * decimation) < 1e-9, ...
    'test_transient_recorder: wrong sample period');
assert(words == 2 || any(expected == 32767), 'test_transient_recorder: saturation not covered');
fprintf('test_transient_recorder(%s): PASS (%d words uploaded, max error %g)\n', storage, total, err);
end

function setScript(path, script)
ch = sfroot().find('-isa', 'Stateflow.EMChart', 'Path', path);
ch.Script = script;
end
