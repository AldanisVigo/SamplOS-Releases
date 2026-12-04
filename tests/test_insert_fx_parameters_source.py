from pathlib import Path
p=Path(__file__).resolve().parents[1]
s=(p/'src/opensampl/opensampl_app.cpp').read_text()
h=(p/'src/opensampl/opensampl_app.h').read_text()
shared=(p/'src/opensampl/shared_fx_parameters.h').read_text()
for term in ['fxParameterDisplay','fxSaturate','FEEDBACK','VINYL','TAPE','TUBE','TRANSFORMER','TRANSISTOR','DIGITAL','VINTAGE CLIP','insertExtra[pad]']:
    assert term in s, term
assert 'insertExtra {}' in h
assert 'const int count = opensampl_fx::parameterCount' in s
for term in ['parameterCount','parameterLabel','THRESHOLD','MAKEUP','ATTACK TIME','SUSTAIN TIME']:
    assert term in shared, term
print('Insert FX source contract checks passed')
