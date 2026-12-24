"""Generate the device's GenICam port description. Register addresses match simulator/Device.cpp."""
from xml.etree.ElementTree import Element, SubElement, indent, ElementTree
from catalog import MODELS, DEFAULT_MODEL, PFNC

def write_description(filename, model=MODELS[DEFAULT_MODEL]):
    root = Element('RegisterDescription', ModelName=model.identity, VendorName='VisionStation',
                   StandardNameSpace='None', SchemaMajorVersion='1', SchemaMinorVersion='0',
                   SchemaSubMinorVersion='1', MajorVersion='2', MinorVersion='0', SubMinorVersion='0',
                   ProductGuid=model.guid(),VersionGuid=model.guid(True),
                   xmlns='http://www.genicam.org/GenApi/Version_1_0')

    def node(kind, name, standard=True):
        return SubElement(root, kind, Name=name, NameSpace='Standard' if standard else 'Custom')

    def fields(parent, **items):
        for k, v in items.items():
            SubElement(parent, k).text = str(v)

    groups = {
        'DeviceControl': 'DeviceVendorName DeviceModelName DeviceSerialNumber DeviceID DeviceVersion DeviceManufacturerInfo',
        'ImageFormatControl': 'SensorWidth SensorHeight Width Height OffsetX OffsetY PixelFormat',
        'AcquisitionControl': ('AcquisitionMode AcquisitionStart AcquisitionStop AcquisitionFrameRate '
                               'TriggerSelector TriggerMode TriggerSource TriggerActivation TriggerSoftware ExposureTime'),
        'AnalogControl': 'Gain GainRaw',
        'Simulation': 'ReferenceBrand ReferenceModel RatedFrameRate GainUnitsPerDb DefaultWidth DefaultHeight DefaultOffsetX DefaultOffsetY DefaultPixelFormat' +
                      (' PixelPitchUm' if model.pitch_um else ''),
        'TransportLayerControl': 'PayloadSize GevSCPSBigEndian'
    }
    for name, names in [('Root', groups), *groups.items()]:
        group = node('Category', name, name!='Simulation')
        for feature in (names.split() if isinstance(names, str) else names):
            fields(group, pFeature=feature)
    for key, addr, size in [('VendorName', 0x48, 32), ('ModelName', 0x68, 32), ('SerialNumber', 0xd8, 16),
                            ('ID', 0xd8, 16), ('Version', 0x88, 32), ('ManufacturerInfo', 0xa8, 48)]:
        fields(node('StringReg', 'Device'+key), Address=hex(addr), Length=size, AccessMode='RO', pPort='Device')
    for key,addr,size in [('ReferenceBrand',0x2100,16),('ReferenceModel',0x2110,32)]:
        fields(node('StringReg',key,False), Address=hex(addr), Length=size, AccessMode='RO', pPort='Device')
    for key,v in zip(['DefaultWidth','DefaultHeight','DefaultOffsetX','DefaultOffsetY'],model.output+model.origin):
        fields(node('Integer',key,False),Value=v)
    fields(node('Float','RatedFrameRate',False),Value=model.rated_fps,Unit='Hz')
    fields(node('Integer','GainUnitsPerDb',False),Value=model.gain_units_per_db)
    fields(node('Integer','DefaultPixelFormat',False), Value=PFNC[model.formats[0]])
    if model.pitch_um:
        fields(node('Float','PixelPitchUm',False),Value=model.pitch_um,Unit='um')

    def register(name, addr, access='RW'):
        key = name+'Reg'
        fields(node('IntReg', key, False), Address=hex(addr), Length=4, AccessMode=access, pPort='Device',
               Sign='Unsigned', Endianess='BigEndian')
        return key

    def enum(name, values, address=None):
        obj = node('Enumeration', name)
        if address is not None:
            fields(obj, pIsLocked='TLParamsLocked')
        for label, value in values.items():
            fields(SubElement(obj, 'EnumEntry', Name=label, NameSpace='Standard'), Value=value)
        if address is None:
            fields(node('Integer', name+'Value', False), Value=next(iter(values.values())))
            fields(obj, pValue=name+'Value')
        else:
            fields(obj, pValue=register(name, address))

    def expression(name, formula, **inputs):
        obj = node('IntSwissKnife', name, name == 'PayloadSize')
        for alias, value in inputs.items():
            SubElement(obj, 'pVariable', Name=alias).text=value
        fields(obj, Formula=formula)

    # The allowed rectangle changes with each origin or dimension write.
    for dimension, offset, size, addr in [('Width','OffsetX',model.sensor[0],0x2000), ('Height','OffsetY',model.sensor[1],0x2004)]:
        fields(node('Integer', 'Sensor'+dimension), Value=size)
        for prop, other, address, minimum in [(dimension,offset,addr,model.increment), (offset,dimension,addr+8,0)]:
            expression(prop+'Limit', f'{size} - V', V=other+'Reg')
            fields(node('Integer', prop), pIsLocked='TLParamsLocked', pValue=register(prop,address),
                   Min=minimum, pMax=prop+'Limit', Inc=model.increment)
    enum('PixelFormat', {name:PFNC[name] for name in model.formats}, 0x2010)
    expression('PayloadSize', 'W * H * ((P >> 16) & 255) / 8', W='Width', H='Height', P='PixelFormatReg')
    fields(node('Integer','TLParamsLocked',False), Visibility='Invisible', Value=0, Min=0, Max=1)
    fields(node('Boolean','GevSCPSBigEndian'), pIsLocked='TLParamsLocked', pValue='PixelByteOrderReg')
    fields(node('MaskedIntReg','PixelByteOrderReg',False), Address='0xd04',Length=4,AccessMode='RW',
           pPort='Device',Cachable='NoCache',Bit=2,Endianess='BigEndian')

    enum('AcquisitionMode', {'Continuous':1,'SingleFrame':2}, 0x2024)
    enum('TriggerSelector', {'FrameStart':0})
    enum('TriggerSource', {'Software':1})
    enum('TriggerActivation', {'RisingEdge':0})
    enum('TriggerMode', {'Off':0, 'On':1}, 0x2028)
    register('Acquire', 0x2020,'WO')
    register('Software', 0x202c,'WO')
    for command, reg, value in [('AcquisitionStart','AcquireReg',1),('AcquisitionStop','AcquireReg',0),
                                ('TriggerSoftware','SoftwareReg',1)]:
        fields(node('Command',command), pValue=reg, CommandValue=value)

    raw_limit=register('GainLimit',0x2030,'RO')
    fields(node('Integer','GainRaw'), pValue=register('Gain',0x2018), Min=0, pMax=raw_limit, Inc=1)
    scale=model.gain_units_per_db
    for key,reg in [('GainConverter','GainRaw'),('GainLimitDb',raw_limit)]:
        fields(node('Converter',key,False),FormulaTo=f'FROM * {scale}.0',
               FormulaFrom=f'TO / {scale}.0', pValue=reg)
    fields(node('Float','Gain'), pValue='GainConverter',Min=0,pMax='GainLimitDb',Unit='dB')
    fields(node('Converter','ExposureTimeConverter',False),FormulaTo='FROM',FormulaFrom='TO',
           pValue=register('Exposure',0x2014))
    for name in ('ExposureTime','ExposureTimeAbs'):
        fields(node('Float',name),pValue='ExposureTimeConverter',Min=model.exposure_us[0],
               Max=model.exposure_us[1],Unit='us')
    fields(node('Converter','RateConverter',False),FormulaTo='1000000.0 / FROM',
           FormulaFrom='1000000.0 / TO',pValue=register('Period',0x201c))
    fields(node('Float','AcquisitionFrameRate'),pValue='RateConverter',Min=1,Max=model.rated_fps,Unit='Hz')
    node('Port','Device')
    indent(root)
    ElementTree(root).write(filename, encoding='utf-8', xml_declaration=True)
