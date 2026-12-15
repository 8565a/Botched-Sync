// zunesync — the firmware catalog for the Zune models Botched Sync can restore:
//   keel     = Zune 30: every released firmware, 1.0 to 3.30, plus two TEST builds
//   scorpius = Zune 4, 8 and 16 (flash): 3.30
// Each file has its size, SHA-256 and download mirrors, and the package (.cab)
// it comes in, for when no direct download works. Plus what each version reports
// once installed (nk prefix) and which bootloader build it carries.
//
// Scorpius: the files are the ones inside Microsoft's ScorpiusBaseline.cab
// (firmware 03.30.00039.00-01620, per its FirmwareUpdate.xml); hashes made here.
// Keel: taken from ZuneFirmwareTransfer's firmware-manifest.json and its catalog
// facts (keel_catalog_facts.cpp):
//   Copyright 2026 ZuneFirmwareTransfer contributors.
//   SPDX-License-Identifier: MIT
//   Permission is hereby granted, free of charge, to any person obtaining a copy
//   of this software and associated documentation files (the "Software"), to
//   deal in the Software without restriction, including without limitation the
//   rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
//   sell copies of the Software, and to permit persons to whom the Software is
//   furnished to do so, subject to the following conditions: The above
//   copyright notice and this permission notice shall be included in all copies
//   or substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS",
//   WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED.
#pragma once

static const char kFirmwareCatalog[] = R"CAT({
 "models": {
  "keel": {
   "name": "Zune 30",
   "retailBuilds": [
    309,
    425,
    435
   ],
   "testBuilds": [
    642
   ],
   "ambiguousBuilds": [
    2
   ],
   "firmware": [
    {
     "version": "1.0",
     "retail": true,
     "nkPrefix": "01.00.00193.00",
     "ebootBuild": 2,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "8cfec23897e261e47cef796685f12220e6f21191397efa417b637e7025777c40",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.0/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0/eboot.bin",
        "https://pixeldrain.com/api/file/nmpjK5Gm",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010000193%20%28v1.0%29/EBOOT.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 10687143,
       "sha256": "5993b9083c34ae20af3bdb223a2674b70153bc9744c74ef6bb28661b4ccfca25",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.0/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0/nk.bin",
        "https://pixeldrain.com/api/file/ePTupefd",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010000193%20%28v1.0%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1307543,
       "sha256": "cb7807a62dfd2cc4e918e36b0d6bbfd89f6e95bbbb4254b2d25a78a480ecb8b2",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.0/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0/recovery.bin",
        "https://pixeldrain.com/api/file/JHmj8zFf",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010000193%20%28v1.0%29/RECOVERY.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 6457986,
      "sha256": "21165639ba3042971b4ab4ab89c21a7c3f2cd07397d41fc9824f1516cb71acda",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/1.0/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0/package.cab",
       "https://pixeldrain.com/api/file/945eea6j"
      ]
     }
    },
    {
     "version": "1.0b186-test",
     "retail": false,
     "nkPrefix": "01.00.00186.00",
     "ebootBuild": 2,
     "ebootTest": true,
     "files": {
      "eboot.bin": {
       "size": 262339,
       "sha256": "11d94de42d80bcd0390fee6641882e38904dd9386e389ecd6d5a22e420f7e582",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.0b186-test/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0b186-test/eboot.bin",
        "https://pixeldrain.com/api/file/dHiULqTP"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 10689955,
       "sha256": "9d947febb71fbe8a528a19fde97df22f35208865329f15c26a2f9412b7067d10",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.0b186-test/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0b186-test/nk.bin",
        "https://pixeldrain.com/api/file/caDP8fvm"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1310075,
       "sha256": "18e6775f512c7d9ea7a59dd76f486609315991306e2aeeb2bb9a25f7ff7b49ee",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.0b186-test/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0b186-test/recovery.bin",
        "https://pixeldrain.com/api/file/PmB5GJdc"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 6479478,
      "sha256": "0246758ff518c78c46e3f271ad05dbed62cc8dd45c06d9a462c8dc016e21f119",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/1.0b186-test/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.0b186-test/package.cab",
       "https://pixeldrain.com/api/file/5zQw47GE"
      ]
     }
    },
    {
     "version": "1.1",
     "retail": true,
     "nkPrefix": "01.01.00322.00",
     "ebootBuild": 309,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "0f3199bf122d3177b98c26416cbb688ed0b6786e5ec0c64719f35fc3c476a6dd",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.1/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.1/eboot.bin",
        "https://pixeldrain.com/api/file/mTwE7sd4",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010100322%20%28v1.1%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 11154839,
       "sha256": "36cb92a22499e2919d76b203aa9bbf17392982b123410d7d8e385fcd12bf35b9",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.1/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.1/nk.bin",
        "https://pixeldrain.com/api/file/FMzUjYmv",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010100322%20%28v1.1%29/NK.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1373735,
       "sha256": "3652cabb75cce0eb95c505c3d16d37309267c6cffba8954b1451cf54b8f21c7d",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.1/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.1/recovery.bin",
        "https://pixeldrain.com/api/file/xtnRH6wH",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010100322%20%28v1.1%29/Recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 6738837,
      "sha256": "12b60325908512b9a36f8b88b6604098f289c19b27d96dcd4a613ba97f9e5a84",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/1.1/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.1/package.cab",
       "https://pixeldrain.com/api/file/JHKNPvyF",
       "https://www.zuneupdate.com/firmware/v4_5/KeelBaseline1.1.cab",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune010100322%20%28v1.1%29/KeelBaseline.cab"
      ]
     }
    },
    {
     "version": "1.2",
     "retail": true,
     "nkPrefix": "01.02.00434.00",
     "ebootBuild": 425,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262339,
       "sha256": "9eeeffe9b4df87b222a32f6b8533e3e69e7864ce7eee0e8dad68404cc9d75c62",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.2/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.2/eboot.bin",
        "https://pixeldrain.com/api/file/khUYCVJB",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010200434%20%28v1.2%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 11031123,
       "sha256": "6ebe668166eafae003bfd721534dccf1557b5a4067a61f7fbc3d0702052ed805",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.2/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.2/nk.bin",
        "https://pixeldrain.com/api/file/YGipi487",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010200434%20%28v1.2%29/NK.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1373075,
       "sha256": "3d120006d1fda8f24e9aa559ab424adb542abddc8a75c8e6e4f5370a60b7ef64",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.2/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.2/recovery.bin",
        "https://pixeldrain.com/api/file/Q31s1XAo",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010200434%20%28v1.2%29/Recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 6673694,
      "sha256": "b7a9151cca6139cbef3cc01b6713e7030f0d1b3dfd14734733c727ab7673074d",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/1.2/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.2/package.cab",
       "https://pixeldrain.com/api/file/mXv4eGUy",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune010200434%20%28v1.2%29/KeelBaseline.cab"
      ]
     }
    },
    {
     "version": "1.3",
     "retail": true,
     "nkPrefix": "01.03.00482.00",
     "ebootBuild": 425,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262339,
       "sha256": "9eeeffe9b4df87b222a32f6b8533e3e69e7864ce7eee0e8dad68404cc9d75c62",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.3/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.3/eboot.bin",
        "https://pixeldrain.com/api/file/S9xfscXg",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010300482%20%28v1.3%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 11039927,
       "sha256": "33dad0a51df7c3256226faf081fecdc4bfc0132cd480a5c52a069890dbfe34d3",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.3/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.3/nk.bin",
        "https://pixeldrain.com/api/file/tvzFaymR",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010300482%20%28v1.3%29/NK.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1366503,
       "sha256": "6b3f6492eb127d006f478606eff54025602a044204f2ee5a8805cf0ca85d1b95",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.3/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.3/recovery.bin",
        "https://pixeldrain.com/api/file/CkqG4snB",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010300482%20%28v1.3%29/Recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 6681372,
      "sha256": "5fc0d581aba5629133ba1a016e53cb24ab8bc4dacbbd7673e9e61f90f5fae303",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/1.3/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.3/package.cab",
       "https://pixeldrain.com/api/file/ACvj94HS",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune010300482%20%28v1.3%29/KeelBaseline.cab"
      ]
     }
    },
    {
     "version": "1.4",
     "retail": true,
     "nkPrefix": "01.04.00485.00",
     "ebootBuild": 425,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262339,
       "sha256": "9eeeffe9b4df87b222a32f6b8533e3e69e7864ce7eee0e8dad68404cc9d75c62",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.4/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.4/eboot.bin",
        "https://pixeldrain.com/api/file/Vd3xxtpp",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010400485%20%28v1.4%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 11040071,
       "sha256": "c36474fa6fc0c6c20b1148b9ab31ffbff682985a1805745cd9c38985daabfba2",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.4/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.4/nk.bin",
        "https://pixeldrain.com/api/file/sXhgpz43",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010400485%20%28v1.4%29/NK.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1366487,
       "sha256": "6629ca165783aa415d9377a44430bd9cf93280e1a5895e754f3334df1d5f6de3",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/1.4/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.4/recovery.bin",
        "https://pixeldrain.com/api/file/qaMWebf6",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune010400485%20%28v1.4%29/Recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 6682255,
      "sha256": "c0f2273b30610dba8f71dab8960c3fdabf3286ff8c421cc8490237c7aaeb035d",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/1.4/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/1.4/package.cab",
       "https://pixeldrain.com/api/file/MpeeKhQB",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune010400485%20%28v1.4%29/KeelBaseline.cab"
      ]
     }
    },
    {
     "version": "2.1",
     "retail": true,
     "nkPrefix": "02.01.01014.00",
     "ebootBuild": 425,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262339,
       "sha256": "9eeeffe9b4df87b222a32f6b8533e3e69e7864ce7eee0e8dad68404cc9d75c62",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.1/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1/eboot.bin",
        "https://pixeldrain.com/api/file/HWEzoRLV",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020101014%20%28v2.1%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 10707667,
       "sha256": "a4509361effec3f238d975c776e01d82481e2dbbe59e6ebe9ac1f411a4ce4ab1",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.1/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1/nk.bin",
        "https://pixeldrain.com/api/file/WrSNbdD5",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020101014%20%28v2.1%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1140587,
       "sha256": "3b2f5f2360db0a6bc4276a873e84668d30d6e03fecd79a4baa9afd650ffa004c",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.1/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1/recovery.bin",
        "https://pixeldrain.com/api/file/jMjCdRt7",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020101014%20%28v2.1%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 5443570,
      "sha256": "6659bd330c1b77bffadc4ee23f1214361a0fa1676e6494239cd310dcf09dda6c",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/2.1/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1/package.cab",
       "https://pixeldrain.com/api/file/QsMuTbpu",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune020101014%20%28v2.1%29/KeelBaseline.Cab"
      ]
     }
    },
    {
     "version": "2.1b4-test",
     "retail": false,
     "nkPrefix": "02.01.00004.00",
     "ebootBuild": 642,
     "ebootTest": true,
     "files": {
      "eboot.bin": {
       "size": 262339,
       "sha256": "c0f4f56135b3eff01e51132136b6968e4a865a8f87b8b84ceb7a7c89a6a2617d",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.1b4-test/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1b4-test/eboot.bin",
        "https://pixeldrain.com/api/file/UHc55TBY",
        "https://archive.org/download/zune-30-keel-v2.14test-firmware/TFAT/eboot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 11290967,
       "sha256": "9d9bd596d94c1b1ec6944daa03191b5c2d8bb2ff5fd5c3ca1150e5c1c294a369",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.1b4-test/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1b4-test/nk.bin",
        "https://pixeldrain.com/api/file/c5BrX1S5",
        "https://archive.org/download/zune-30-keel-v2.14test-firmware/TFAT/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1231851,
       "sha256": "25acc9fdb7bb0319a593f369d01f0b0f4506ae2875f4c896249b2748f3026db7",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.1b4-test/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1b4-test/recovery.bin",
        "https://pixeldrain.com/api/file/kyczg937",
        "https://archive.org/download/zune-30-keel-v2.14test-firmware/TFAT/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 5713754,
      "sha256": "c34331eadaabe7b816b176b7c75cd8e8bdf61f2d9dbff92c3f36e86bc30294df",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/2.1b4-test/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.1b4-test/package.cab",
       "https://pixeldrain.com/api/file/J7ttKx62"
      ]
     }
    },
    {
     "version": "2.2",
     "retail": true,
     "nkPrefix": "02.02.01040.00",
     "ebootBuild": 425,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262339,
       "sha256": "9eeeffe9b4df87b222a32f6b8533e3e69e7864ce7eee0e8dad68404cc9d75c62",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.2/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.2/eboot.bin",
        "https://pixeldrain.com/api/file/8Sj74W7M",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020101014%20%28v2.1%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 10709075,
       "sha256": "f2b21e4e926f7ec804e38d7bbead001a21f520b04603a3725f09fef4bdeb3454",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.2/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.2/nk.bin",
        "https://pixeldrain.com/api/file/HfadkGYt",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020201040%20%28v2.2%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1140631,
       "sha256": "ddcb5ed9eb3fbd48c1354d9f9e10a5f039bf877c41c607f7d8bc50b14240b44a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.2/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.2/recovery.bin",
        "https://pixeldrain.com/api/file/VqDgKtqr",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020201040%20%28v2.2%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 5434288,
      "sha256": "bc8d92d981684169024295a2487165281fbb3a10f5fcf009e9cfb67f066bbc0f",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/2.2/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.2/package.cab",
       "https://pixeldrain.com/api/file/B6BsE7Ut"
      ]
     }
    },
    {
     "version": "2.3",
     "retail": true,
     "nkPrefix": "02.03.01145.00",
     "ebootBuild": 435,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "de7815a8976d21219e4d2057616a220417c745272594e34bc1fb25e615093c3a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.3/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.3/eboot.bin",
        "https://pixeldrain.com/api/file/YdGzKZQd",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020501614%20%28v2.5%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 10718411,
       "sha256": "1f41ccf6a4d68a64296c0d2ce8333cd39b2b3cbdbd1e32c670346895b3442907",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.3/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.3/nk.bin",
        "https://pixeldrain.com/api/file/vvbSfLgh",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020301145%20%28v2.3%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1141039,
       "sha256": "83866cfaf20517cc4f65b59ec7865812d232e61dbb96d93568e853a4a99d47c1",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.3/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.3/recovery.bin",
        "https://pixeldrain.com/api/file/5HVA8gXZ",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020301145%20%28v2.3%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 5441736,
      "sha256": "1fbcf8ae430c3f5bd557f74d9506c6ec13eee97b132d22208b71f98dabf05744",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/2.3/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.3/package.cab",
       "https://pixeldrain.com/api/file/r5Js3pEJ"
      ]
     }
    },
    {
     "version": "2.5",
     "retail": true,
     "nkPrefix": "02.05.01614.00",
     "ebootBuild": 435,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "de7815a8976d21219e4d2057616a220417c745272594e34bc1fb25e615093c3a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.5/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.5/eboot.bin",
        "https://pixeldrain.com/api/file/PkZTwQiV",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020501614%20%28v2.5%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 11905887,
       "sha256": "4d806b6a7cc64fb9f061ee4b18ca3f3d67885835fbd0900dd569ad316c209177",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.5/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.5/nk.bin",
        "https://pixeldrain.com/api/file/tuRhbibV",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020501614%20%28v2.5%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1192271,
       "sha256": "c22c8f8edee31a63ee2cb9b53ba1fc9475cf2c898e74e561d2603e8ef2e1e923",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/2.5/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.5/recovery.bin",
        "https://pixeldrain.com/api/file/ScHa4uhF",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune020501614%20%28v2.5%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 5999876,
      "sha256": "8ee296495dd6cef438a0740fda8e5cbe697d769204346067e06e2cd4502f156b",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/2.5/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/2.5/package.cab",
       "https://pixeldrain.com/api/file/WtUBuWMg",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune020501614%20%28v2.5%29/KeelBaseline.Cab"
      ]
     }
    },
    {
     "version": "3.0",
     "retail": true,
     "nkPrefix": "03.00.00225.00",
     "ebootBuild": 435,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "de7815a8976d21219e4d2057616a220417c745272594e34bc1fb25e615093c3a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.0/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.0/eboot.bin",
        "https://pixeldrain.com/api/file/PDyVXa8E",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune030100050%20%28v3.1%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 13932647,
       "sha256": "14b1920495714fb7977decdeea0370d543bf664d45d391ad646225c3db77d957",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.0/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.0/nk.bin",
        "https://pixeldrain.com/api/file/22thsL47",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune030000435%20%28v3.0%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1203439,
       "sha256": "ca77a8dacbf44c41ef5df55c13f96588203cbeaf76b1d27b8ee9725e3bba369d",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.0/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.0/recovery.bin",
        "https://pixeldrain.com/api/file/HEAGwfge",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune030000435%20%28v3.0%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 6654424,
      "sha256": "a35129375bcd46328e2a4494f73f6d215c9bb0c8bac7e51b02b526c3245303d4",
      "urls": [
       "https://zune-firmware-archive.pages.dev/keel/3.0/package.cab",
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.0/package.cab",
       "https://pixeldrain.com/api/file/NFyYtZCb"
      ]
     }
    },
    {
     "version": "3.1",
     "retail": true,
     "nkPrefix": "03.01.00050.00",
     "ebootBuild": 435,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "de7815a8976d21219e4d2057616a220417c745272594e34bc1fb25e615093c3a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.1/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.1/eboot.bin",
        "https://pixeldrain.com/api/file/brXtEPga",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune030100050%20%28v3.1%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 13936491,
       "sha256": "1c9c5c6cc8531c39d7c00634bf7c59f4f7379f46a93a2fff509d911e8a97a974",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.1/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.1/nk.bin",
        "https://pixeldrain.com/api/file/MDA9S9iF",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune030100050%20%28v3.1%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1203463,
       "sha256": "545a95b6ec6723323e1b790ad5b35784251d21f671a8613555fb4f058007085d",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.1/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.1/recovery.bin",
        "https://pixeldrain.com/api/file/3ou4zBnM",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune030100050%20%28v3.1%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 35828734,
      "sha256": "a0d9b6217d9a8a32c5a41cfd73d6f058f36b7aca9169693912d5392034460625",
      "urls": [
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.1/package.cab",
       "https://pixeldrain.com/api/file/xF9A2dhp",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune030100050%20%28v3.1%29/KeelBaseline.Cab"
      ]
     }
    },
    {
     "version": "3.2b34",
     "retail": true,
     "nkPrefix": "03.20.00034.00",
     "ebootBuild": 435,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "de7815a8976d21219e4d2057616a220417c745272594e34bc1fb25e615093c3a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.2b34/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b34/eboot.bin",
        "https://pixeldrain.com/api/file/6LFQyKy3",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune032000034%20%28v3.2%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 13938151,
       "sha256": "510f73115a288a17172c8e6a78210cd51a730c446ab7329c2a795819178b2e31",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.2b34/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b34/nk.bin",
        "https://pixeldrain.com/api/file/aFCFeDe2",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune032000034%20%28v3.2%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1203311,
       "sha256": "11fd3ba2ae26cd0b5aefe66e3c7a6b62886fed055609971e2ee89cc04faf23dd",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.2b34/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b34/recovery.bin",
        "https://pixeldrain.com/api/file/H6tCJZ1D",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune032000034%20%28v3.2%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 35828540,
      "sha256": "f2365d428e94c775fad1b028fe4308f400043008fffdf12c14b120e0ed308f9b",
      "urls": [
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b34/package.cab",
       "https://pixeldrain.com/api/file/ifDMNCK3",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune032000034%20%28v3.2%29/KeelBaseline.Cab"
      ]
     }
    },
    {
     "version": "3.2b35",
     "retail": true,
     "nkPrefix": "03.20.00035.00",
     "ebootBuild": 435,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "de7815a8976d21219e4d2057616a220417c745272594e34bc1fb25e615093c3a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.2b35/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b35/eboot.bin",
        "https://pixeldrain.com/api/file/bNAk22e2",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune032000034%20%28v3.2%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 13938139,
       "sha256": "1ca553ae5856fdf941ad48bd80d2bebb4c2869c2d7447182a2c3fb75d1aff9ce",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.2b35/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b35/nk.bin",
        "https://pixeldrain.com/api/file/gNTEQAro",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune032000035%20%28v3.2%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1203323,
       "sha256": "40602ef5b1d53e82d47e913904e503dbad337cb610c1a4b3def0d446713cd571",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.2b35/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b35/recovery.bin",
        "https://pixeldrain.com/api/file/pkUzKP4G",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune032000035%20%28v3.2%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 35824002,
      "sha256": "22623c8040281b8e08a49586473043d3b98334edabced7ecfefa8b94cfb6780c",
      "urls": [
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.2b35/package.cab",
       "https://pixeldrain.com/api/file/3HecEqyM"
      ]
     }
    },
    {
     "version": "3.30",
     "retail": true,
     "nkPrefix": "03.30.00039.00",
     "ebootBuild": 435,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 262315,
       "sha256": "de7815a8976d21219e4d2057616a220417c745272594e34bc1fb25e615093c3a",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.30/eboot.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.30/eboot.bin",
        "https://pixeldrain.com/api/file/UbMBC4Ax",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune033000039%20%28v3.3%29/EBoot.bin"
       ],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 13939507,
       "sha256": "81951eaf10feb868e2f2818aea64d15f0b2b6484458454c2655efd0668c13a11",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.30/nk.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.30/nk.bin",
        "https://pixeldrain.com/api/file/1fCkZk7y",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune033000039%20%28v3.3%29/nk.bin"
       ],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1203343,
       "sha256": "059b33a8de1b8188204eeec01e4508bb9bb53eb310d4d5372e920c27673e867c",
       "urls": [
        "https://zune-firmware-archive.pages.dev/keel/3.30/recovery.bin",
        "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.30/recovery.bin",
        "https://pixeldrain.com/api/file/rsa8BUjj",
        "https://archive.org/download/zune-30-keel-firmware/Raw%20Bins/Zune033000039%20%28v3.3%29/recovery.bin"
       ],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 35832824,
      "sha256": "0aaa0fe19d261cef741cba4fa51876a112378e056679ad227efcd35604d5bb8e",
      "urls": [
       "https://f005.backblazeb2.com/file/zune-firmware-archive/keel/3.30/package.cab",
       "https://pixeldrain.com/api/file/TPrqeQAQ",
       "https://www.zuneupdate.com/firmware/v4_5/KeelBaseline.cab",
       "https://raw.githubusercontent.com/simulacra10/zunefirmware-upgrade/master/KeelBaseline.Cab",
       "https://drive.usercontent.google.com/download?id=1tRF20Nr_GtKJmZEqXnhV0qkxMlICl0kn&export=download&confirm=t",
       "https://archive.org/download/zune-30-keel-firmware/Cab%20Installers/Zune033000039%20%28v3.3%29/KeelBaseline.cab",
       "https://archive.org/download/updating-the-zune-firmware/Firmware%20Package/KeelBaseline.cab",
       "https://web.archive.org/web/20161130233906id_/http://resources.zune.net/firmware/v3_3/Keel03300039.cab"
      ]
     }
    }
   ]
  },
  "scorpius": {
   "name": "Zune 4, 8 or 16",
   "retailBuilds": [
    799,
    1003,
    1040,
    1613,
    1620
   ],
   "testBuilds": [],
   "ambiguousBuilds": [],
   "firmware": [
    {
     "version": "3.30",
     "retail": true,
     "nkPrefix": "03.30.00039.00",
     "ebootBuild": 1620,
     "ebootTest": false,
     "files": {
      "eboot.bin": {
       "size": 218175,
       "sha256": "583f6b3354470b26d15a18c593f7a7d445408499581aab2a3bcb1b7420553ddb",
       "urls": [],
       "inPackage": "EBoot.bin"
      },
      "nk.bin": {
       "size": 12403075,
       "sha256": "930526252d8e496486f9897a45fbd0f0bfe47379f1a4aa33d1c2ec72fa1541b1",
       "urls": [],
       "inPackage": "nk.bin"
      },
      "recovery.bin": {
       "size": 1279923,
       "sha256": "eea9fcfc315bea9d67e512b727b42ab576205b1635356e52478aeb7a75813cc3",
       "urls": [],
       "inPackage": "recovery.bin"
      }
     },
     "package": {
      "size": 35414947,
      "sha256": "614221a6eb8b0850b180ef0ce63b4baedc98ca4d429949fe30ff40151f33f371",
      "urls": [
       "https://www.zuneupdate.com/firmware/v4_5/ScorpiusBaseline.cab",
       "https://raw.githubusercontent.com/simulacra10/zunefirmware-upgrade/master/ScorpiusBaseline.Cab",
       "https://archive.org/download/updating-the-zune-firmware/Firmware%20Package/ScorpiusBaseline.cab"
      ]
     }
    }
   ]
  }
 }
})CAT";
