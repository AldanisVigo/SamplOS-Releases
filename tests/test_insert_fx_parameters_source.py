from pathlib import Path
p=Path(__file__).resolve().parents[1]
s=(p/'src/opensampl/opensampl_app.cpp').read_text()
h=(p/'src/opensampl/opensampl_app.h').read_text()
shared=(p/'src/opensampl/shared_fx_parameters.h').read_text()
fx = (p/'src/opensampl/opensampl_fx_presets.cpp').read_text()
for term in ['fxParameterDisplay','fxSaturate','FEEDBACK','insertExtra[pad]']:
    assert term in s, term
for term in ['fxParameterDisplay','VINYL','TAPE','TUBE','TRANSFORMER','TRANSISTOR','DIGITAL','VINTAGE CLIP']:
    assert term in fx, term
assert 'insertExtra {}' in h
assert 'const int count = opensampl_fx::padParameterCount' in s
assert 'arrangerParameterCount(padArrangerEffect(type))' in (p/'src/opensampl/pad_extended_fx.h').read_text()
for term in ['parameterCount','parameterLabel','THRESHOLD','MAKEUP','ATTACK TIME','SUSTAIN TIME']:
    assert term in shared, term
print('Insert FX source contract checks passed')
