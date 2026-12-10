function add_transient_recorder()
%ADD_TRANSIENT_RECORDER Add the transient recorder to Project A.
%   See doc/transient_recorder.md. Run once on models without the recorder:
%
%   ipc.sldd      TrecCommand, TrecStatus; com2ctrl.rec, ctrl2com.rec
%   LabPSU_CPU01  Transient Recorder in "Voltage Control" (10 kHz ISR),
%                 channels: output voltage measurement, voltage loop output
%                 (current reference); command from com2ctrl.rec, status to
%                 ctrl2com.rec
%   LabPSU_CPU02  REC_* keys in sciProtocol (source: sciProtocol.m),
%                 com2ctrl.rec bypasses the mainFsm chart

here = fileparts(mfilename('fullpath'));
sfull = fileparts(here);
root = fileparts(sfull);
addpath(sfull, fullfile(sfull, 'data'), fullfile(root, 'control', 'scripts'), ...
    fullfile(root, 'control', 'subsystems'), fullfile(root, 'control', 'models'), ...
    fullfile(root, 'control', 'data'), fullfile(root, 'control', 'plant'));

updateIpcDictionary(fullfile(sfull, 'data', 'ipc.sldd'));
updateCpu01('LabPSU_CPU01');
updateCpu02('LabPSU_CPU02', fullfile(here, 'sciProtocol.m'));
end

% -------------------------------------------------------------------------
function updateIpcDictionary(path)
[TrecCommand, TrecStatus] = trec_bus_definitions();
dd = Simulink.data.dictionary.open(path);
sec = getSection(dd, 'Design Data');
setEntry(sec, 'TrecCommand', TrecCommand);
setEntry(sec, 'TrecStatus', TrecStatus);
addElement(sec, 'com2ctrl', 'rec', 'Bus: TrecCommand', 'transient recorder command');
addElement(sec, 'ctrl2com', 'rec', 'Bus: TrecStatus', 'transient recorder status and chunk');
saveChanges(dd);
close(dd);
end

function setEntry(sec, name, value)
if exist(sec, name)
    setValue(getEntry(sec, name), value);
else
    addEntry(sec, name, value);
end
end

function addElement(sec, busName, elName, type, description)
e = getEntry(sec, busName);
bus = getValue(e);
if any(strcmp({bus.Elements.Name}, elName))
    return
end
el = Simulink.BusElement;
el.Name = elName;
el.DataType = type;
el.Description = description;
bus.Elements(end + 1) = el;
setValue(e, bus);
end

% -------------------------------------------------------------------------
function updateCpu01(mdl)
load_system(mdl);
vc = [mdl '/Voltage Control'];

% Default value of ctrl2com: add rec = 0 to the constant bus.
def = [mdl '/Subsystem'];
bc = [def '/Bus Creator'];
n = str2double(get_param(bc, 'Inputs'));
set_param(bc, 'Inputs', num2str(n + 1));
add_block('simulink/Sources/Constant', [def '/recDefault'], 'Value', '0', ...
    'OutDataTypeStr', 'Bus: TrecStatus', 'Position', [-120 260 -60 290]);
h = add_line(def, 'recDefault/1', sprintf('Bus Creator/%d', n + 1));
set_param(h, 'Name', 'rec');

% Voltage Control: recorder with command in, status out.
p = get_param(vc, 'PortHandles');
nIn = numel(p.Inport);
nOut = numel(p.Outport);
add_block('simulink/Sources/In1', [vc '/recCommand'], 'Position', [-150 330 -120 344], ...
    'Port', num2str(nIn + 1));
add_block('simulink/Sinks/Out1', [vc '/recStatus'], 'Position', [520 318 550 332], ...
    'Port', num2str(nOut + 1));
add_block('simulink/Signal Routing/Bus Selector', [vc '/recCtrlOut'], ...
    'OutputSignals', 'ctrlOut', 'Position', [250 140 255 180]);
add_block('simulink/Signal Routing/Mux', [vc '/recSignals'], 'Inputs', '2', ...
    'Position', [310 270 315 310]);
load_system('TransientRecorderLib');
add_block('TransientRecorderLib/Transient Recorder', [vc '/Transient Recorder'], ...
    'Position', [360 280 480 350], 'NumChannels', '2', 'Depth', '10000', ...
    'Decimation', '1', 'FullScale', '[50 20]', 'CallPeriod', 'VoltageControl_ts');

add_line(vc, 'Model/1', 'recCtrlOut/1', 'autorouting', 'smart');
h = add_line(vc, 'simV/1', 'recSignals/1', 'autorouting', 'smart');
set_param(h, 'Name', '');
add_line(vc, 'recCtrlOut/1', 'recSignals/2', 'autorouting', 'smart');
add_line(vc, 'recSignals/1', 'Transient Recorder/1', 'autorouting', 'smart');
add_line(vc, 'recCommand/1', 'Transient Recorder/2', 'autorouting', 'smart');
add_line(vc, 'Transient Recorder/1', 'recStatus/1', 'autorouting', 'smart');

% Top level: com2ctrl.rec -> Voltage Control, recorder status -> ctrl2com.rec.
add_block('simulink/Signal Routing/From', [mdl '/FromRec'], 'GotoTag', 'ipc', ...
    'Position', [150 700 190 720]);
add_block('simulink/Signal Routing/Bus Selector', [mdl '/recCommandSel'], ...
    'OutputSignals', 'rec', 'Position', [230 690 235 730]);
add_line(mdl, 'FromRec/1', 'recCommandSel/1', 'autorouting', 'smart');
add_line(mdl, 'recCommandSel/1', sprintf('Voltage Control/%d', nIn + 1), 'autorouting', 'smart');

ba = [mdl '/Bus Assignment'];
assigned = get_param(ba, 'AssignedSignals');
set_param(ba, 'AssignedSignals', [assigned ',rec']);
nAssigned = numel(strsplit(assigned, ','));
add_line(mdl, sprintf('Voltage Control/%d', nOut + 1), ...
    sprintf('Bus Assignment/%d', nAssigned + 2), 'autorouting', 'smart');

save_system(mdl);
close_system(mdl);
end

% -------------------------------------------------------------------------
function updateCpu02(mdl, sourceFile)
load_system(mdl);
sp = [mdl '/SciProtocol'];
fn = [sp '/sciProtocol'];

% New code with recorder input and output.
chart = sfroot().find('-isa', 'Stateflow.EMChart', 'Path', fn);
chart.Script = fileread(sourceFile);
chart.find('Name', 'rec', 'Scope', 'Input').DataType = 'Bus: TrecStatus';
chart.find('Name', 'recCommand', 'Scope', 'Output').DataType = 'Bus: TrecCommand';

% ctrl2com.rec -> sciProtocol input 4
sel = [sp '/Bus Selector'];
set_param(sel, 'OutputSignals', [get_param(sel, 'OutputSignals') ',rec']);
nSel = numel(get_param(sel, 'PortHandles').Outport);
add_line(sp, sprintf('Bus Selector/%d', nSel), 'sciProtocol/4', 'autorouting', 'smart');

% sciProtocol output 7 -> com2ctrl.rec (Bus Creator input 5)
bc = [sp '/Bus Creator'];
n = str2double(get_param(bc, 'Inputs'));
set_param(bc, 'Inputs', num2str(n + 1));
h = add_line(sp, 'sciProtocol/7', sprintf('Bus Creator/%d', n + 1), 'autorouting', 'smart');
set_param(h, 'Name', 'rec');

% The mainFsm chart builds com2ctrl field by field and leaves rec out:
% assign rec from the protocol output after the chart.
fsmLine = get_param([mdl '/mainFsm'], 'LineHandles');
delete_line(fsmLine.Outport(1));
add_block('simulink/Signal Routing/Bus Assignment', [mdl '/recAssign'], ...
    'AssignedSignals', 'rec', 'Position', [560 300 640 360]);
add_block('simulink/Signal Routing/Bus Selector', [mdl '/recCommandSel'], ...
    'OutputSignals', 'rec', 'Position', [480 380 485 420]);
add_line(mdl, 'mainFsm/1', 'recAssign/1', 'autorouting', 'smart');
add_line(mdl, 'SciProtocol/1', 'recCommandSel/1', 'autorouting', 'smart');
add_line(mdl, 'recCommandSel/1', 'recAssign/2', 'autorouting', 'smart');
add_line(mdl, 'recAssign/1', 'Subsystem1/1', 'autorouting', 'smart');

save_system(mdl);
close_system(mdl);
end
