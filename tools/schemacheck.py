# Check a JSON file against a JSON Schema (draft-07 subset: the keywords RecompLauncher's schema uses).
# Usage: python -P tools/schemacheck.py schema.json file.json
# Schema: https://recomplauncher.com/schema/recomplauncher.json
import json
import re
import sys


def type_ok(value, name):
    if name == 'object':
        return isinstance(value, dict)
    if name == 'array':
        return isinstance(value, list)
    if name == 'string':
        return isinstance(value, str)
    if name == 'boolean':
        return isinstance(value, bool)
    if name == 'integer':
        return isinstance(value, int) and not isinstance(value, bool)
    if name == 'number':
        return isinstance(value, (int, float)) and not isinstance(value, bool)
    if name == 'null':
        return value is None
    raise ValueError('unknown type ' + name)


KNOWN = {'$schema', '$id', '$ref', 'title', 'description', 'examples', 'default', 'definitions',
         'deprecated', 'deprecationMessage', 'type', 'enum', 'const', 'pattern', 'minLength',
         'minimum', 'maximum', 'exclusiveMinimum', 'items', 'minItems', 'maxItems', 'uniqueItems',
         'contains', 'required', 'properties', 'additionalProperties', 'propertyNames', 'allOf',
         'anyOf', 'not', 'if', 'then'}


def check(root, schema, value, path, errors):
    if schema is True:
        return
    if schema is False:
        errors.append(path + ': not allowed')
        return
    unknown = set(schema) - KNOWN
    if unknown:
        raise ValueError('schema keyword not handled: ' + ', '.join(sorted(unknown)))
    if '$ref' in schema:
        target = root
        for part in schema['$ref'].lstrip('#/').split('/'):
            target = target[part]
        check(root, target, value, path, errors)
    if 'type' in schema:
        names = schema['type'] if isinstance(schema['type'], list) else [schema['type']]
        if not any(type_ok(value, n) for n in names):
            errors.append('%s: expected %s' % (path, '/'.join(names)))
            return
    if 'enum' in schema and value not in schema['enum']:
        errors.append('%s: %r is not one of %r' % (path, value, schema['enum']))
    if 'const' in schema and value != schema['const']:
        errors.append('%s: must be %r' % (path, schema['const']))
    if isinstance(value, str):
        if 'pattern' in schema and not re.search(schema['pattern'], value):
            errors.append('%s: %r does not match %s' % (path, value, schema['pattern']))
        if len(value) < schema.get('minLength', 0):
            errors.append(path + ': too short')
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        if 'minimum' in schema and value < schema['minimum']:
            errors.append(path + ': below minimum')
        if 'maximum' in schema and value > schema['maximum']:
            errors.append(path + ': above maximum')
        if 'exclusiveMinimum' in schema and value <= schema['exclusiveMinimum']:
            errors.append(path + ': not above exclusiveMinimum')
    if isinstance(value, list):
        if len(value) < schema.get('minItems', 0):
            errors.append(path + ': too few items')
        if 'maxItems' in schema and len(value) > schema['maxItems']:
            errors.append(path + ': too many items')
        if schema.get('uniqueItems') and len({json.dumps(v, sort_keys=True) for v in value}) != len(value):
            errors.append(path + ': items repeat')
        if 'items' in schema:
            for i, item in enumerate(value):
                check(root, schema['items'], item, '%s[%d]' % (path, i), errors)
        if 'contains' in schema and not any(passes(root, schema['contains'], item) for item in value):
            errors.append(path + ': no item matches "contains"')
    if isinstance(value, dict):
        for key in schema.get('required', []):
            if key not in value:
                errors.append('%s: missing "%s"' % (path, key))
        props = schema.get('properties', {})
        for key, item in value.items():
            if 'propertyNames' in schema:
                check(root, schema['propertyNames'], key, '%s (key "%s")' % (path, key), errors)
            if key in props:
                check(root, props[key], item, path + '.' + key, errors)
            elif 'additionalProperties' in schema:
                check(root, schema['additionalProperties'], item, path + '.' + key, errors)
    for sub in schema.get('allOf', []):
        check(root, sub, value, path, errors)
    if 'anyOf' in schema and not any(passes(root, sub, value) for sub in schema['anyOf']):
        errors.append(path + ': matches none of "anyOf"')
    if 'not' in schema and passes(root, schema['not'], value):
        errors.append(path + ': matches "not"')
    if 'if' in schema and 'then' in schema and passes(root, schema['if'], value):
        check(root, schema['then'], value, path, errors)


def passes(root, schema, value):
    errors = []
    check(root, schema, value, '', errors)
    return not errors


def main():
    schema = json.load(open(sys.argv[1], encoding='utf-8'))
    data = json.load(open(sys.argv[2], encoding='utf-8'))
    errors = []
    check(schema, schema, data, '$', errors)
    for line in errors:
        print(line)
    print('%s: %d errors' % (sys.argv[2], len(errors)))
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
