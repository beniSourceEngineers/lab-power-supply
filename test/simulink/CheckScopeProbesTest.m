classdef CheckScopeProbesTest < matlab.unittest.TestCase
%CHECKSCOPEPROBESTEST Tests of simulink_full/check_scope_probes.m.
%   Run with the project open: runtests('test/simulink/CheckScopeProbesTest.m')
%   The tests change LabPSU_CPU01 in memory only and never save it.

    properties (Constant)
        Model = 'LabPSU_CPU01'
        Sub = 'LabPSU_CPU01/Current Control'
    end

    methods (TestMethodSetup)
        function loadModel(testCase)
            testCase.assumeFalse(bdIsLoaded(testCase.Model), 'Close LabPSU_CPU01 first.');
            load_system(testCase.Model);
            testCase.addTeardown(@() close_system(testCase.Model, 0));
        end
    end

    methods (Test)
        function findsAllProbes(testCase)
            probes = check_scope_probes(testCase.Model);
            testCase.verifyEqual([probes.id], 1:4);
            testCase.verifyEqual(probes(4).path, 'LabPSU_CPU01/Voltage Control/Probe 4');
            testCase.verifyEqual(Simulink.ID.getFullName(probes(4).sid), probes(4).path);
        end

        function rejectsADuplicateId(testCase)
            set_param([testCase.Sub '/Probe ID 2'], 'Value', '4');
            text = testCase.failure();
            testCase.verifySubstring(text, 'ID 4 is used by 2 probes');
            testCase.verifySubstring(text, 'Current Control/Probe 2</a>');
            testCase.verifySubstring(text, 'Voltage Control/Probe 4</a>');
        end

        function rejectsAnIdOutOfRange(testCase)
            for value = {'0', '17', '1.5'}
                set_param([testCase.Sub '/Probe ID 2'], 'Value', value{1});
                testCase.verifySubstring(testCase.failure(), 'The ID must be 1 to 16');
            end
        end

        function rejectsAnIdThatIsNotConstant(testCase)
            delete_line(testCase.Sub, 'Probe ID 2/1', 'Probe 2/1');
            testCase.verifySubstring(testCase.failure(), 'must be a Constant block');
            add_line(testCase.Sub, 'reference/1', 'Probe 2/1');
            testCase.verifySubstring(testCase.failure(), 'must be a Constant block');
        end

        function rejectsTooManyProbes(testCase)
            for id = 5:16
                testCase.addProbe(id);
            end
            testCase.verifyNumElements(check_scope_probes(testCase.Model), 16);
            testCase.addProbe(17);
            testCase.verifySubstring(testCase.failure(), 'Too many probes: 17');
        end

        function acceptsAModelWithoutProbes(testCase)
            blocks = find_system(testCase.Model, 'LookUnderMasks', 'all', 'BlockType', 'CFunction');
            for k = 1:numel(blocks)
                set_param(blocks{k}, 'Commented', 'on');
            end
            testCase.verifyEmpty(check_scope_probes(testCase.Model));
        end

        function modelUpdateRunsTheCheck(testCase)
            set_param([testCase.Sub '/Probe ID 2'], 'Value', '1');
            try
                set_param(testCase.Model, 'SimulationCommand', 'update');
                testCase.verifyFail('The update did not fail.');
            catch e
                testCase.verifyEqual(e.cause{1}.identifier, 'Scope:probes');
            end
        end
    end

    methods
        function addProbe(testCase, id)
            s = testCase.Sub;
            add_block([s '/Probe 1'], sprintf('%s/Extra %d', s, id));
            add_block([s '/Probe ID 1'], sprintf('%s/Extra ID %d', s, id), 'Value', num2str(id));
            add_line(s, sprintf('Extra ID %d/1', id), sprintf('Extra %d/1', id));
            add_line(s, 'reference/1', sprintf('Extra %d/2', id));
        end

        function text = failure(testCase)
            text = '';
            try
                check_scope_probes(testCase.Model);
            catch e
                testCase.verifyEqual(e.identifier, 'Scope:probes');
                text = e.message;
            end
        end
    end
end
