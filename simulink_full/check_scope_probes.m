function probes = check_scope_probes(model)
%CHECK_SCOPE_PROBES Find and check the probes of the transient recorder.
%   CHECK_SCOPE_PROBES(MODEL) lists all probes of MODEL with links to their
%   blocks in the Diagnostic Viewer. The InitFcn of LabPSU_CPU01 calls it, so
%   it runs at every model update and build.
%
%   Error:   two probes with the same ID, an ID outside 1..SCOPE_NUM_CHANNELS
%            (ScopeShared.h), an ID that is not a Constant block, or more
%            probes than channels.
%   Warning: the model has no probe.
%
%   A probe is a C Function block that calls SCOPE_probeSampleF32 or
%   SCOPE_probeSampleU32. Commented-out blocks and referenced models are not
%   searched.
%
%   PROBES = CHECK_SCOPE_PROBES(MODEL) also returns a struct array with the
%   fields id, sid and path, sorted by id.

load_system(model);
maxId = num_channels();
blocks = find_system(model, 'LookUnderMasks', 'all', 'FollowLinks', 'on', ...
    'MatchFilter', @Simulink.match.activeVariants, 'IncludeCommented', 'off', ...
    'RegExp', 'on', 'BlockType', '^CFunction$', 'OutputCode', '\<SCOPE_probeSample(F32|U32)\s*\(');

probes = struct('id', {}, 'sid', {}, 'path', {});
for k = 1:numel(blocks)
    probes(k).id = probe_id(blocks{k});
    probes(k).sid = Simulink.ID.getSID(blocks{k});
    probes(k).path = regexprep(blocks{k}, '\s+', ' ');
end

if isempty(probes)
    sldiagviewer.reportWarning(sprintf( ...
        'Transient recorder: %s has no probe, so nothing can be recorded.', model));
    return
end
[~, order] = sort([probes.id]);     % NaN (no constant ID) comes last
probes = probes(order);
ids = [probes.id];

problems = {};
if numel(probes) > maxId
    problems{end+1} = sprintf('Too many probes: %d, but there are only %d channels. All probes:\n%s', ...
        numel(probes), maxId, list(probes));
end
bad = isnan(ids);
if any(bad)
    problems{end+1} = sprintf('The ID must be a Constant block connected to the probe:\n%s', list(probes(bad)));
end
bad = ~isnan(ids) & (ids < 1 | ids > maxId | ids ~= round(ids));
if any(bad)
    problems{end+1} = sprintf('The ID must be 1 to %d:\n%s', maxId, list(probes(bad)));
end
for id = unique(ids(~isnan(ids)))
    same = ids == id;
    if nnz(same) > 1
        problems{end+1} = sprintf('ID %g is used by %d probes:\n%s', id, nnz(same), list(probes(same))); %#ok<AGROW>
    end
end
if ~isempty(problems)
    error('Scope:probes', '%s', sprintf('Transient recorder, probes in %s:\n%s', model, strjoin(problems, newline)));
end

sldiagviewer.reportInfo(sprintf('Transient recorder: %d of %d channels used in %s:\n%s', ...
    numel(probes), maxId, model, list(probes)));
end

function id = probe_id(block)
% NaN if the ID is not a constant.
id = NaN;
ports = get_param(block, 'PortHandles');
line = get_param(ports.Inport(1), 'Line');
if line < 0 || get_param(line, 'SrcBlockHandle') < 0
    return
end
source = get_param(line, 'SrcBlockHandle');
if strcmp(get_param(source, 'BlockType'), 'Constant')
    value = slResolve(get_param(source, 'Value'), source);
    if isa(value, 'Simulink.Parameter')
        value = value.Value;
    end
    if isscalar(value)
        id = double(value);
    end
end
end

function text = list(probes)
% One line per probe. The link highlights the block in the model.
lines = arrayfun(@(p) sprintf('  ID %g: <a href="matlab:Simulink.ID.hilite(''%s'')">%s</a>', ...
    p.id, p.sid, p.path), probes, 'UniformOutput', false);
text = strjoin(lines, newline);
end

function n = num_channels()
header = fileread(fullfile(fileparts(mfilename('fullpath')), '..', 'scope', 'ScopeShared.h'));
n = str2double(regexp(header, '#define\s+SCOPE_NUM_CHANNELS\s+(\d+)U', 'tokens', 'once'));
assert(isscalar(n) && ~isnan(n), 'SCOPE_NUM_CHANNELS not found in ScopeShared.h');
end
