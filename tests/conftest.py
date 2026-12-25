"""Every assembly that any test makes is also made with the C core, which must agree in every detail."""
import pytest

from corelib import compare
from panasm.assembler import Assembler


@pytest.fixture(autouse=True)
def compared_with_the_c_core(monkeypatch):
    original = Assembler.assemble_source

    def assemble_source(self, source):
        before = len(self.sink.diagnostics)
        settings = {"warnings_as_errors": self.sink.warnings_as_errors, "max_errors": self.sink.max_errors}
        result = original(self, source)
        if before == 0:
            compare(self, source, result, self.sink.diagnostics, settings)
        return result

    monkeypatch.setattr(Assembler, "assemble_source", assemble_source)
