class smoke_test extends uvm_test;
    `uvm_component_utils(smoke_test)
    function new(string name = "smoke_test", uvm_component parent = null);
        super.new(name, parent);
    endfunction
    virtual task run_phase(uvm_phase phase);
        phase.raise_objection(this);
        `uvm_info("SMOKE", "开始测试", UVM_LOW)
        phase.drop_objection(this);
    endtask
endclass
