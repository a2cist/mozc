import unittest

from generate import generate


class GeneratorTest(unittest.TestCase):
    def test_order_and_shared_reading(self):
        a = "おおやま\t大山\ttest"
        b = "おおやま\t大谷間\ttest"
        self.assertEqual(generate(a + "\n" + b), generate(b + "\n" + a))

    def test_invalid(self):
        row = "やまもと\t山本\ttest"
        for bad in ["", "# comment", row + "\n" + row, row + "\tmore",
                    "やま\t山\ttest", "やまもと\t山本\t", "やまもと\t山\\本\ttest",
                    "やまもと\t山\u200b本\ttest", "やまもと\t山本\"\ttest"]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                generate(bad)


if __name__ == "__main__":
    unittest.main()
